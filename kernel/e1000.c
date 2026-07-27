#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "proc.h"
#include "defs.h"
#include "e1000_dev.h"

#define TX_RING_SIZE 16
static struct tx_desc tx_ring[TX_RING_SIZE] __attribute__((aligned(16)));
static char *tx_bufs[TX_RING_SIZE];

#define RX_RING_SIZE 16
static struct rx_desc rx_ring[RX_RING_SIZE] __attribute__((aligned(16)));
static char *rx_bufs[RX_RING_SIZE];

// remember where the e1000's registers live.
static volatile uint32 *regs;

struct spinlock e1000_lock;

// called by pci_init().
// xregs is the memory address at which the
// e1000's registers are mapped.
// this code loosely follows the initialization directions
// in Chapter 14 of Intel's Software Developer's Manual.
void
e1000_init(uint32 *xregs)
{
  int i;

  initlock(&e1000_lock, "e1000");

  regs = xregs;

  // Reset the device
  regs[E1000_IMS] = 0; // disable interrupts
  regs[E1000_CTL] |= E1000_CTL_RST;
  regs[E1000_IMS] = 0; // redisable interrupts
  __sync_synchronize();

  // [E1000 14.5] Transmit initialization
  memset(tx_ring, 0, sizeof(tx_ring));
  for (i = 0; i < TX_RING_SIZE; i++) {
    tx_ring[i].status = E1000_TXD_STAT_DD;
    tx_ring[i].addr = 0;
    tx_bufs[i] = 0;
  }
  regs[E1000_TDBAL] = (uint64) tx_ring;
  if(sizeof(tx_ring) % 128 != 0)
    panic("e1000");
  regs[E1000_TDLEN] = sizeof(tx_ring);
  regs[E1000_TDH] = regs[E1000_TDT] = 0;
  
  // [E1000 14.4] Receive initialization
  memset(rx_ring, 0, sizeof(rx_ring));
  for (i = 0; i < RX_RING_SIZE; i++) {
    rx_bufs[i] = kalloc();
    if (!rx_bufs[i])
      panic("e1000");
    rx_ring[i].addr = (uint64) rx_bufs[i];
  }
  regs[E1000_RDBAL] = (uint64) rx_ring;
  if(sizeof(rx_ring) % 128 != 0)
    panic("e1000");
  regs[E1000_RDH] = 0;
  regs[E1000_RDT] = RX_RING_SIZE - 1;
  regs[E1000_RDLEN] = sizeof(rx_ring);

  // filter by qemu's MAC address, 52:54:00:12:34:56
  regs[E1000_RA] = 0x12005452;
  regs[E1000_RA+1] = 0x5634 | (1<<31);
  // multicast table
  for (int i = 0; i < 4096/32; i++)
    regs[E1000_MTA + i] = 0;

  // transmitter control bits.
  regs[E1000_TCTL] = E1000_TCTL_EN |  // enable
    E1000_TCTL_PSP |                  // pad short packets
    (0x10 << E1000_TCTL_CT_SHIFT) |   // collision stuff
    (0x40 << E1000_TCTL_COLD_SHIFT);
  regs[E1000_TIPG] = 10 | (8<<10) | (6<<20); // inter-pkt gap

  // receiver control bits.
  regs[E1000_RCTL] = E1000_RCTL_EN | // enable receiver
    E1000_RCTL_BAM |                 // enable broadcast
    E1000_RCTL_SZ_2048 |             // 2048-byte rx buffers
    E1000_RCTL_SECRC;                // strip CRC
  
  // ask e1000 for receive interrupts.
  regs[E1000_RDTR] = 0; // interrupt after every received packet (no timer)
  regs[E1000_RADV] = 0; // interrupt after every packet (no timer)
  regs[E1000_IMS] = (1 << 7); // RXDW -- Receiver Descriptor Write Back
}

int
e1000_transmit(char *buf, int len)
{
  acquire(&e1000_lock);

  // 1. 获取硬件期待的下一个发送描述符索引 (TDT)
  uint32 idx = regs[E1000_TDT];

  // 2. 检查描述符是否仍处于发送中 (DD 标志位为 0 表示网卡还没发完)
  if ((tx_ring[idx].status & E1000_TXD_STAT_DD) == 0) {
    release(&e1000_lock);
    return -1; // 缓冲区已满，放弃发送
  }

  // 3. 如果该描述符之前挂载过旧的 buffer，释放旧内存
  if (tx_bufs[idx]) {
    kfree(tx_bufs[idx]);
    tx_bufs[idx] = 0;
  }

  // 4. 填充新的数据包描述符
  tx_bufs[idx] = buf;
  tx_ring[idx].addr = (uint64)buf;
  tx_ring[idx].length = len;
  
  // CMD 设置:
  // E1000_TXD_CMD_EOP: End of Packet (包的结束)
  // E1000_TXD_CMD_RS: Report Status (让硬件发完后把 status 的 DD 位置 1)
  tx_ring[idx].cmd = E1000_TXD_CMD_EOP | E1000_TXD_CMD_RS;
  tx_ring[idx].status = 0; // 清置状态位

  // 5. 推进 TDT 指针通知硬件开始 DMA 发送
  regs[E1000_TDT] = (idx + 1) % TX_RING_SIZE;

  release(&e1000_lock);
  return 0;
}

void
e1000_recv(void)
{
  acquire(&e1000_lock);

  // 1. RDT + 1 是下一个硬件可能写入数据的描述符
  uint32 idx = (regs[E1000_RDT] + 1) % RX_RING_SIZE;

  // 2. 循环处理所有已经完成 DMA 写入的包 (DD 标志位置位)
  while (rx_ring[idx].status & E1000_RXD_STAT_DD) {
    char *buf = rx_bufs[idx];
    int len = rx_ring[idx].length;

    // 3. 为该描述符分配一块全新的内存页供网卡下次接收使用
    char *new_buf = kalloc();
    if (!new_buf) {
      panic("e1000_recv: kalloc failed");
    }

    rx_bufs[idx] = new_buf;
    rx_ring[idx].addr = (uint64)new_buf;
    rx_ring[idx].status = 0; // 重置 DD 标志位

    // 4. 更新 RDT 指针，告诉硬件这个槽位已被空出
    regs[E1000_RDT] = idx;

    // 5. 将接收到的数据包提交给协议栈 (注意：在释放锁前或解锁后递交)
    // 递交后 net_rx 会接管 buf 的释放，或者交给 ip_rx
    release(&e1000_lock);
    net_rx(buf, len);
    acquire(&e1000_lock);

    // 移动到下一个 slot
    idx = (regs[E1000_RDT] + 1) % RX_RING_SIZE;
  }

  release(&e1000_lock);
}

void
e1000_intr(void)
{
  // tell the e1000 we've seen this interrupt;
  // without this the e1000 won't raise any
  // further interrupts.
  regs[E1000_ICR] = 0xffffffff;

  e1000_recv();
}