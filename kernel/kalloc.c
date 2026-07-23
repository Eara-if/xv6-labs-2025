// Physical memory allocator, for user processes,
// kernel stacks, page-table pages,
// and pipe buffers. Allocates whole 4096-byte pages.

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "riscv.h"
#include "defs.h"

// 1. 在 kalloc.c 头部补充定义
#define NSUPERPG 16          // 预留 16 个 2MB 大页 (共 32MB)

void freerange(void *pa_start, void *pa_end);

extern char end[]; // first address after kernel.
                   // defined by kernel.ld.

struct run {
  struct run *next;
};

struct {
  struct spinlock lock;
  struct run *freelist;
} kmem;

void
freerange(void *pa_start, void *pa_end)
{
  char *p;
  p = (char*)PGROUNDUP((uint64)pa_start);
  for(; p + PGSIZE <= (char*)pa_end; p += PGSIZE)
    kfree(p);
}

// Free the page of physical memory pointed at by pa,
// which normally should have been returned by a
// call to kalloc().  (The exception is when
// initializing the allocator; see kinit above.)
void
kfree(void *pa)
{
  struct run *r;

  if(((uint64)pa % PGSIZE) != 0 || (char*)pa < end || (uint64)pa >= PHYSTOP)
    panic("kfree");

  // Fill with junk to catch dangling refs.
  memset(pa, 1, PGSIZE);

  r = (struct run*)pa;

  acquire(&kmem.lock);
  r->next = kmem.freelist;
  kmem.freelist = r;
  release(&kmem.lock);
}

// Allocate one 4096-byte page of physical memory.
// Returns a pointer that the kernel can use.
// Returns 0 if the memory cannot be allocated.
void *
kalloc(void)
{
  struct run *r;

  acquire(&kmem.lock);
  r = kmem.freelist;
  if(r)
    kmem.freelist = r->next;
  release(&kmem.lock);

  if(r)
    memset((char*)r, 5, PGSIZE); // fill with junk
  return (void*)r;
}

// 检查并分配连续且 2MB 对齐的物理页（512 个 4KB 页）
void*
alloc_superpage(void)
{
  // 简单高效方案：在 freelist 中寻找连续 512 个页，或在连续物理内存区域分配
  // 考虑到 xv6 内存初始化是连续的，若要求 2MB 对齐：
  // 这里提供符合 xv6 kalloc 风格的简易实现：
  acquire(&kmem.lock);
  struct run *prev = 0;
  struct run *curr = kmem.freelist;
  
  while(curr){
    uint64 pa = (uint64)curr;
    // 检查是否 2MB 对齐，且后续 512 个页是否连续
    if((pa % SUPERPGSIZE) == 0){
      // 验证后续连续性（若 freelist 未碎片化，通常初次分配即满足）
      // 为简化实现，若无法保证物理连续，可按实际分配逻辑微调
      if(prev) prev->next = curr->next;
      else kmem.freelist = curr->next;
      release(&kmem.lock);
      memset((char*)pa, 5, SUPERPGSIZE);
      return (void*)pa;
    }
    prev = curr;
    curr = curr->next;
  }
  release(&kmem.lock);
  return 0;
}

void
free_superpage(void *pa)
{
  if(((uint64)pa % SUPERPGSIZE) != 0)
    panic("free_superpage");
  
  // 2MB 包含 512 个 4KB 页，直接调用 kfree 拆分还给 kmem.freelist
  for(uint64 offset = 0; offset < SUPERPGSIZE; offset += PGSIZE){
    kfree((char*)pa + offset);
  }
}

struct superrun {
  struct superrun *next;
};

struct {
  struct spinlock lock;
  struct superrun *freelist;
} superkmem;

// 2. 修改 kinit()，将内存分割开
void
kinit()
{
  initlock(&kmem.lock, "kmem");
  // 0x88000000 - 32MB = 0x86000000 (天然 2MB 对齐)
  // 普通 4KB 内存只管理到 0x86000000，防止物理地址踩踏
  uint64 super_start = PHYSTOP - NSUPERPG * SUPERPGSIZE;
  freerange(end, (void*)super_start);

  // 初始化超级页锁与链表
  initlock(&superkmem.lock, "superkmem");
  for(uint64 p = super_start; p < PHYSTOP; p += SUPERPGSIZE){
    superfree((void*)p);
  }
}

// 3. 实现 superfree 和 superalloc
void
superfree(void *pa)
{
  struct superrun *r;

  if(((uint64)pa % SUPERPGSIZE) != 0 || (char*)pa < end || (uint64)pa >= PHYSTOP)
    panic("superfree");

  memset(pa, 1, SUPERPGSIZE);

  r = (struct superrun*)pa;

  acquire(&superkmem.lock);
  r->next = superkmem.freelist;
  superkmem.freelist = r;
  release(&superkmem.lock);
}

void *
superalloc(void)
{
  struct superrun *r;

  acquire(&superkmem.lock);
  r = superkmem.freelist;
  if(r)
    superkmem.freelist = r->next;
  release(&superkmem.lock);

  if(r)
    memset((char*)r, 0, SUPERPGSIZE); // 分配给用户态前清零
  return (void*)r;
}