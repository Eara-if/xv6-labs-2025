#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "riscv.h"
#include "defs.h"

#define PA2INDEX(pa) (((uint64)(pa) - KERNBASE) / PGSIZE)
#define MAX_PAGES ((PHYSTOP - KERNBASE) / PGSIZE)
void freerange(void *pa_start, void *pa_end);

extern char end[];

struct run {
  struct run *next;
};

struct {
  struct spinlock lock;
  struct run *freelist;
} kmem;

struct {
  struct spinlock lock;
  int count[MAX_PAGES];
} ref_cnt;

void
kinit()
{
  initlock(&kmem.lock, "kmem");
  initlock(&ref_cnt.lock, "ref_cnt");
  
  // 显式清零引用计数数组
  acquire(&ref_cnt.lock);
  memset(ref_cnt.count, 0, sizeof(ref_cnt.count));
  release(&ref_cnt.lock);

  freerange(end, (void*)PHYSTOP);
}

void
freerange(void *pa_start, void *pa_end)
{
  char *p;
  p = (char*)PGROUNDUP((uint64)pa_start);
  for(; p + PGSIZE <= (char*)pa_end; p += PGSIZE) {
    ref_cnt.count[PA2INDEX(p)] = 1;
    kfree(p);
  }
}

void
inc_ref(void *pa)
{
  uint64 idx = PA2INDEX(pa);
  if (pa < (void*)KERNBASE || (uint64)pa >= PHYSTOP)
    panic("inc_ref: invalid pa");

  acquire(&ref_cnt.lock);
  ref_cnt.count[idx]++;
  release(&ref_cnt.lock);
}

int
get_ref(void *pa)
{
  uint64 idx = PA2INDEX(pa);
  if (pa < (void*)KERNBASE || (uint64)pa >= PHYSTOP)
    return 0;

  acquire(&ref_cnt.lock);
  int c = ref_cnt.count[idx];
  release(&ref_cnt.lock);
  return c;
}

void
kfree(void *pa)
{
  struct run *r;

  if(((uint64)pa % PGSIZE) != 0 || (char*)pa < end || (uint64)pa >= PHYSTOP)
    panic("kfree");

  acquire(&ref_cnt.lock);
  uint64 idx = PA2INDEX(pa);
  if (ref_cnt.count[idx] < 1)
    panic("kfree: count < 1");
  
  ref_cnt.count[idx]--;
  if (ref_cnt.count[idx] > 0) {
    release(&ref_cnt.lock);
    return; // 还有其他进程引用，暂不放回 freelist
  }
  release(&ref_cnt.lock);

  // 引用计数降为 0，填充垃圾数据并回收
  memset(pa, 1, PGSIZE);
  acquire(&kmem.lock);
  r = (struct run*)pa;
  r->next = kmem.freelist;
  kmem.freelist = r;
  release(&kmem.lock);
}

void *
kalloc(void)
{
  struct run *r;

  acquire(&kmem.lock);
  r = kmem.freelist;
  if(r)
    kmem.freelist = r->next;
  release(&kmem.lock);

  if(r) {
    memset((char*)r, 5, PGSIZE);
    acquire(&ref_cnt.lock);
    ref_cnt.count[PA2INDEX(r)] = 1;
    release(&ref_cnt.lock);
  }
  return (void*)r;
}