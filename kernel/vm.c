#include "param.h"
#include "types.h"
#include "memlayout.h"
#include "elf.h"
#include "riscv.h"
#include "defs.h"
#include "spinlock.h"
#include "proc.h"
#include "fs.h"

/*
 * the kernel's page table.
 */
pagetable_t kernel_pagetable;

extern char etext[];  // kernel.ld sets this to end of kernel code.

extern char trampoline[]; // trampoline.S

// Make a direct-map page table for the kernel.
pagetable_t
kvmmake(void)
{
  pagetable_t kpgtbl;

  kpgtbl = (pagetable_t) kalloc();
  memset(kpgtbl, 0, PGSIZE);

  // uart registers
  kvmmap(kpgtbl, UART0, UART0, PGSIZE, PTE_R | PTE_W);

  // virtio mmio disk interface
  kvmmap(kpgtbl, VIRTIO0, VIRTIO0, PGSIZE, PTE_R | PTE_W);

#ifdef LAB_NET
  // PCI-E ECAM (configuration space), for pci.c
  kvmmap(kpgtbl, 0x30000000L, 0x30000000L, 0x10000000, PTE_R | PTE_W);

  // pci.c maps the e1000's registers here.
  kvmmap(kpgtbl, 0x40000000L, 0x40000000L, 0x20000, PTE_R | PTE_W);
#endif  

  // PLIC
  kvmmap(kpgtbl, PLIC, PLIC, 0x4000000, PTE_R | PTE_W);

  // map kernel text executable and read-only.
  kvmmap(kpgtbl, KERNBASE, KERNBASE, (uint64)etext-KERNBASE, PTE_R | PTE_X);

  // map kernel data and the physical RAM we'll make use of.
  kvmmap(kpgtbl, (uint64)etext, (uint64)etext, PHYSTOP-(uint64)etext, PTE_R | PTE_W);

  // map the trampoline for trap entry/exit to
  // the highest virtual address in the kernel.
  kvmmap(kpgtbl, TRAMPOLINE, (uint64)trampoline, PGSIZE, PTE_R | PTE_X);

  // allocate and map a kernel stack for each process.
  proc_mapstacks(kpgtbl);
  
  return kpgtbl;
}

// Initialize the kernel_pagetable, shared by all CPUs.
void
kvminit(void)
{
  kernel_pagetable = kvmmake();
}

// Switch the current CPU's h/w page table register to
// the kernel's page table, and enable paging.
void
kvminithart()
{
  // wait for any previous writes to the page table memory to finish.
  sfence_vma();

  w_satp(MAKE_SATP(kernel_pagetable));

  // flush stale entries from the TLB.
  sfence_vma();
}

pte_t *
walk(pagetable_t pagetable, uint64 va, int alloc)
{
  if(va >= MAXVA)
    panic("walk");

  for(int level = 2; level > 0; level--) {
    pte_t *pte = &pagetable[PX(level, va)];
    if(*pte & PTE_V) {
      if(PTE_LEAF(*pte)) {
        return pte; 
      }
      pagetable = (pagetable_t)PTE2PA(*pte);
    } else {
      if(!alloc || (pagetable = (pde_t*)kalloc()) == 0)
        return 0;
      memset(pagetable, 0, PGSIZE);
      *pte = PA2PTE(pagetable) | PTE_V;
    }
  }
  return &pagetable[PX(0, va)];
}

pte_t *
walk_level(pagetable_t pagetable, uint64 va, int alloc, int *level_out)
{
  if(va >= MAXVA)
    panic("walk");

  for(int level = 2; level > 0; level--) {
    pte_t *pte = &pagetable[PX(level, va)];
    if(*pte & PTE_V) {
      if(PTE_LEAF(*pte)) {
        if(level_out) *level_out = level;
        return pte;
      }
      pagetable = (pagetable_t)PTE2PA(*pte);
    } else {
      if(!alloc || (pagetable = (pde_t*)kalloc()) == 0)
        return 0;
      memset(pagetable, 0, PGSIZE);
      *pte = PA2PTE(pagetable) | PTE_V;
    }
  }
  if(level_out) *level_out = 0;
  return &pagetable[PX(0, va)];
}

uint64
walkaddr(pagetable_t pagetable, uint64 va)
{
  pte_t *pte;
  uint64 pa;
  int level;

  if(va >= MAXVA)
    return 0;

  pte = walk_level(pagetable, va, 0, &level);
  if(pte == 0)
    return 0;
  if((*pte & PTE_V) == 0)
    return 0;
  if((*pte & PTE_U) == 0)
    return 0;
    
  pa = PTE2PA(*pte);
  
  if(level == 1) {
    pa += (va % SUPERPGSIZE);
  } else {
    pa += (va % PGSIZE); // 补齐普通 4KB 页的内页偏移
  }
  
  return pa;
}

void
kvmmap(pagetable_t kpgtbl, uint64 va, uint64 pa, uint64 sz, int perm)
{
  if(mappages(kpgtbl, va, sz, pa, perm) != 0)
    panic("kvmmap");
}

int
mappages(pagetable_t pagetable, uint64 va, uint64 size, uint64 pa, int perm)
{
  uint64 a, last;
  pte_t *pte;

  if((va % PGSIZE) != 0)
    panic("mappages: va not aligned");

  if((size % PGSIZE) != 0)
    panic("mappages: size not aligned");

  if(size == 0)
    panic("mappages: size");
  
  a = va;
  last = va + size - PGSIZE;
  for(;;){
    if((pte = walk(pagetable, a, 1)) == 0)
      return -1;
    if(*pte & PTE_V)
      panic("mappages: remap");
    *pte = PA2PTE(pa) | perm | PTE_V;
    if(a == last)
      break;
    a += PGSIZE;
    pa += PGSIZE;
  }
  return 0;
}

pagetable_t
uvmcreate()
{
  pagetable_t pagetable;
  pagetable = (pagetable_t) kalloc();
  if(pagetable == 0)
    return 0;
  memset(pagetable, 0, PGSIZE);
  return pagetable;
}

int
demote_superpage(pagetable_t pagetable, uint64 va)
{
  int level;
  pte_t *pte = walk_level(pagetable, va, 0, &level);
  if(!pte || !(*pte & PTE_V) || level != 1)
    return -1;

  uint64 pa_super = PTE2PA(*pte);
  uint flags = PTE_FLAGS(*pte);

  pagetable_t l0 = (pagetable_t)kalloc();
  if(l0 == 0)
    return -1;
  memset(l0, 0, PGSIZE);

  for(int j = 0; j < 512; j++){
    l0[j] = PA2PTE(pa_super + j * PGSIZE) | flags;
  }

  *pte = PA2PTE(l0) | PTE_V;
  sfence_vma(); // 刷新 TLB
  return 0;
}

void
uvmunmap(pagetable_t pagetable, uint64 va, uint64 npages, int do_free)
{
  uint64 a, end;
  pte_t *pte;
  int level;

  if((va % PGSIZE) != 0)
    panic("uvmunmap: not aligned");

  end = va + npages * PGSIZE;

  for(a = va; a < end; ){
    if((pte = walk_level(pagetable, a, 0, &level)) == 0){
      a += PGSIZE;
      continue;
    }
    if((*pte & PTE_V) == 0){
      a += PGSIZE;
      continue;
    }

    // 遇到 Level 1 超级页
    if(level == 1 && (*pte & (PTE_R | PTE_W | PTE_X))){
      // 只有当当前虚拟地址 2MB 对齐，且剩余解映射空间 >= 2MB 时，才直接按大页整体释放
      if((a % SUPERPGSIZE == 0) && (end - a >= SUPERPGSIZE)){
        uint64 pa = PTE2PA(*pte);
        if(do_free){
          superfree((void*)pa);
        }
        *pte = 0;
        a += SUPERPGSIZE;
        continue;
      } else {
        // 否则（解映射超级页中的一部分），必须先降级（Demote）为 512 个 4KB 小页
        if(demote_superpage(pagetable, a) < 0)
          panic("uvmunmap: demote failed");
        
        // 降级完成后重新 walk 取得 Level 0 的 PTE
        pte = walk_level(pagetable, a, 0, &level);
        if(!pte || !(*pte & PTE_V))
          panic("uvmunmap: re-walk after demote failed");
      }
    }

    // 释放普通 4KB 页
    uint64 pa = PTE2PA(*pte);
    if(do_free){
      kfree((void*)pa);
    }
    *pte = 0;
    a += PGSIZE;
  }
}

uint64
uvmalloc(pagetable_t pagetable, uint64 oldsz, uint64 newsz, int xperm)
{
  char *mem;
  uint64 a;

  if(newsz < oldsz)
    return oldsz;

  oldsz = PGROUNDUP(oldsz);
  for(a = oldsz; a < newsz; ){
    if((a % SUPERPGSIZE == 0) && (a + SUPERPGSIZE <= newsz)){
      mem = superalloc();
      if(mem != 0){
        memset(mem, 0, SUPERPGSIZE); // 分配大页后必须清零
        if(mappages_super(pagetable, a, SUPERPGSIZE, (uint64)mem, PTE_R|PTE_U|xperm) == 0){
          a += SUPERPGSIZE;
          continue;
        }
        superfree(mem);
      }
    }

    mem = kalloc();
    if(mem == 0){
      uvmdealloc(pagetable, a, oldsz);
      return 0;
    }
    memset(mem, 0, PGSIZE);
    if(mappages(pagetable, a, PGSIZE, (uint64)mem, PTE_R|PTE_U|xperm) != 0){
      kfree(mem);
      uvmdealloc(pagetable, a, oldsz);
      return 0;
    }
    a += PGSIZE;
  }
  return newsz;
}

int
mappages_super(pagetable_t pagetable, uint64 va, uint64 size, uint64 pa, int perm)
{
  uint64 a, last;

  if((va % SUPERPGSIZE) != 0)
    panic("mappages_super: va not aligned");
  if((size % SUPERPGSIZE) != 0)
    panic("mappages_super: size not aligned");

  a = va;
  last = va + size - SUPERPGSIZE;

  for(;;){
    pte_t *pte2 = &pagetable[PX(2, a)];
    if((*pte2 & PTE_V) == 0) {
      pagetable_t l1 = (pagetable_t)kalloc();
      if(l1 == 0) return -1;
      memset(l1, 0, PGSIZE);
      *pte2 = PA2PTE(l1) | PTE_V;
    }
    
    pagetable_t l1 = (pagetable_t)PTE2PA(*pte2);
    pte_t *pte1 = &l1[PX(1, a)];

    if(*pte1 & PTE_V)
      panic("mappages_super: remap");

    *pte1 = PA2PTE(pa) | perm | PTE_V;

    if(a == last)
      break;
    a += SUPERPGSIZE;
    pa += SUPERPGSIZE;
  }
  
  return 0;
}

uint64
uvmdealloc(pagetable_t pagetable, uint64 oldsz, uint64 newsz)
{
  if(newsz >= oldsz)
    return oldsz;

  if(PGROUNDUP(newsz) < PGROUNDUP(oldsz)){
    int npages = (PGROUNDUP(oldsz) - PGROUNDUP(newsz)) / PGSIZE;
    uvmunmap(pagetable, PGROUNDUP(newsz), npages, 1);
  }

  return newsz;
}

void
freewalk(pagetable_t pagetable)
{
  for(int i = 0; i < 512; i++){
    pte_t pte = pagetable[i];
    if((pte & PTE_V) && (pte & (PTE_R | PTE_W | PTE_X)) == 0){
      uint64 child = PTE2PA(pte);
      freewalk((pagetable_t)child);
      pagetable[i] = 0;
    } else if(pte & PTE_V){
      pagetable[i] = 0;
    }
  }
  kfree((void*)pagetable);
}

void
uvmfree(pagetable_t pagetable, uint64 sz)
{
  if(sz > 0)
    uvmunmap(pagetable, 0, PGROUNDUP(sz)/PGSIZE, 1);
  freewalk(pagetable);
}

int
uvmcopy(pagetable_t old, pagetable_t new, uint64 sz)
{
  pte_t *pte;
  uint64 pa, i;
  uint flags;
  char *mem;
  int level;

  for(i = 0; i < sz; ){
    if((pte = walk_level(old, i, 0, &level)) == 0) {
      i += PGSIZE;
      continue;
    }
    if((*pte & PTE_V) == 0) {
      i += PGSIZE;
      continue;
    }

    pa = PTE2PA(*pte);
    flags = PTE_FLAGS(*pte);

    if(level == 1) {
      mem = superalloc();
      if(mem == 0)
        goto err;

      memmove(mem, (char*)pa, SUPERPGSIZE);

      if(mappages_super(new, i, SUPERPGSIZE, (uint64)mem, flags) < 0){
        superfree(mem);
        goto err;
      }

      i += SUPERPGSIZE;
      continue;
    }

    if((mem = kalloc()) == 0)
      goto err;
    memmove(mem, (char*)pa, PGSIZE);
    if(mappages(new, i, PGSIZE, (uint64)mem, flags) < 0){
      kfree(mem);
      goto err;
    }

    i += PGSIZE;
  }
  return 0;

err:
  uvmunmap(new, 0, i / PGSIZE, 1);
  return -1;
}

void
uvmclear(pagetable_t pagetable, uint64 va)
{
  pte_t *pte;
  
  pte = walk(pagetable, va, 0);
  if(pte == 0)
    panic("uvmclear");
  *pte &= ~PTE_U;
}

int
copyout(pagetable_t pagetable, uint64 dstva, char *src, uint64 len)
{
  uint64 n, va0, pa0;
  pte_t *pte;

  while(len > 0){
    va0 = PGROUNDDOWN(dstva);
    if (va0 >= MAXVA)
      return -1;

    pa0 = walkaddr(pagetable, dstva); // 此时 pa0 已包含完整的物理内页偏移
    if(pa0 == 0) {
      return -1;
    }

    if((pte = walk(pagetable, va0, 0)) == 0) {
      return -1;
    }

    if((*pte & PTE_W) == 0)
      return -1;
    
    n = PGSIZE - (dstva - va0);
    if(n > len)
      n = len;
    memmove((void *)pa0, src, n);

    len -= n;
    src += n;
    dstva = va0 + PGSIZE;
  }
  return 0;
}

int
copyin(pagetable_t pagetable, char *dst, uint64 srcva, uint64 len)
{
  uint64 n, va0, pa0;
  
  while(len > 0){
    va0 = PGROUNDDOWN(srcva);
    pa0 = walkaddr(pagetable, va0);
    if(pa0 == 0) {
      if((pa0 = vmfault(pagetable, va0, 0)) == 0) {
        return -1;
      }
    }
    n = PGSIZE - (srcva - va0);
    if(n > len)
      n = len;
    memmove(dst, (void *)(pa0 + (srcva - va0)), n);

    len -= n;
    dst += n;
    srcva = va0 + PGSIZE;
  }
  return 0;
}

int
copyinstr(pagetable_t pagetable, char *dst, uint64 srcva, uint64 max)
{
  uint64 n, va0, pa0;
  int got_null = 0;

  while(got_null == 0 && max > 0){
    va0 = PGROUNDDOWN(srcva);
    pa0 = walkaddr(pagetable, va0);
    
    if(pa0 == 0) {
      if((pa0 = vmfault(pagetable, va0, 0)) == 0)
        return -1;
    }

    n = PGSIZE - (srcva - va0);
    if(n > max)
      n = max;

    char *p = (char *) (pa0 + (srcva - va0));
    while(n > 0){
      if(*p == '\0'){
        *dst = '\0';
        got_null = 1;
        break;
      } else {
        *dst = *p;
      }
      --n;
      --max;
      p++;
      dst++;
    }

    srcva = va0 + PGSIZE;
  }
  if(got_null){
    return 0;
  } else {
    return -1;
  }
}

uint64
vmfault(pagetable_t pagetable, uint64 va, int read)
{
  uint64 mem;
  struct proc *p = myproc();

  if (va >= p->sz)
    return 0;
    
  va = PGROUNDDOWN(va);
  
  if(ismapped(pagetable, va)) {
    return 0;
  }
  
  mem = (uint64) kalloc();
  if(mem == 0)
    return 0;
    
  memset((void *) mem, 0, PGSIZE);
  
  if (mappages(pagetable, va, PGSIZE, mem, PTE_W|PTE_U|PTE_R) != 0) {
    kfree((void *)mem);
    return 0;
  }
  return mem;
}

int
ismapped(pagetable_t pagetable, uint64 va) {
  pte_t *pte = walk(pagetable, va, 0);
  if (pte == 0) {
    return 0;
  }
  if (*pte & PTE_V){
    return 1;
  }
  return 0;
}

void
vmprint_level(pagetable_t pagetable, int level, uint64 base_va)
{
  for(int i = 0; i < 512; i++){
    pte_t pte = pagetable[i];
    if(pte & PTE_V){
      uint64 child_va = base_va;
      if(level == 2) child_va |= ((uint64)i << 30);
      else if(level == 1) child_va |= ((uint64)i << 21);
      else if(level == 0) child_va |= ((uint64)i << 12);

      uint64 pa = PTE2PA(pte);

      // 使用 %p 打印 16 位 16 进制填充的虚拟地址 child_va
      if(level == 2){
        printf("..%p: pte %p pa %p\n", (void*)child_va, (void*)pte, (void*)pa);
      } else if(level == 1){
        printf(".. ..%p: pte %p pa %p\n", (void*)child_va, (void*)pte, (void*)pa);
      } else if(level == 0){
        printf(".. .. ..%p: pte %p pa %p\n", (void*)child_va, (void*)pte, (void*)pa);
      }

      // 如果不是叶子节点（PTE_R/W/X 均未置位），递归向下打印下一级页表
      if((pte & (PTE_R | PTE_W | PTE_X)) == 0){
        vmprint_level((pagetable_t)pa, level - 1, child_va);
      }
    }
  }
}

void
vmprint(pagetable_t pagetable)
{
  printf("page table %p\n", pagetable);
  vmprint_level(pagetable, 2, 0);
}


#ifdef LAB_PGTBL
pte_t*
pgpte(pagetable_t pagetable, uint64 va) {
  return walk(pagetable, va, 0);
}
#endif