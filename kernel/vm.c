#include "param.h"
#include "types.h"
#include "memlayout.h"
#include "elf.h"
#include "riscv.h"
#include "defs.h"
#include "fs.h"
#include "proc.h"

/*
 * the kernel's page table.
 */
pagetable_t kernel_pagetable;

// etext是内核代码段（kernel text）结束的地址，
extern char etext[];  // kernel.ld sets this to end of kernel code.

extern char trampoline[]; // trampoline.S

/*
 * create a direct-map page table for the kernel.
 只在操作系统启动时调用一次，作用是初始化内核的 “主页表”（kernel_pagetable）
 */
void
kvminit()
{
  // 页表的定义：是由页表项（PTE）组成的数组，每个PTE占8字节，一页有512个PTE
  kernel_pagetable = (pagetable_t) kalloc(); // 分配空闲物理内存，分配一页大小，4kb,存储内核页表
  memset(kernel_pagetable, 0, PGSIZE); // 把kernel_pagetable中的每一个字节的值都设置为0

  // uart registers
  // kvmmap第一个参数为虚拟地址，第二个参数为物理地址
  kvmmap(UART0, UART0, PGSIZE, PTE_R | PTE_W); // 把虚拟地址UART0+PGSIZE直接映射到物理地址UART0+PGSIZE

  // virtio mmio disk interface
  kvmmap(VIRTIO0, VIRTIO0, PGSIZE, PTE_R | PTE_W);

  // CLINT
  kvmmap(CLINT, CLINT, 0x10000, PTE_R | PTE_W);

  // PLIC
  kvmmap(PLIC, PLIC, 0x400000, PTE_R | PTE_W);

  // map kernel text executable and read-only.
  kvmmap(KERNBASE, KERNBASE, (uint64)etext-KERNBASE, PTE_R | PTE_X);

  // map kernel data and the physical RAM we'll make use of.
  kvmmap((uint64)etext, (uint64)etext, PHYSTOP-(uint64)etext, PTE_R | PTE_W);

  // map the trampoline for trap entry/exit to
  // the highest virtual address in the kernel.
  kvmmap(TRAMPOLINE, (uint64)trampoline, PGSIZE, PTE_R | PTE_X);
}

// Switch h/w page table register to the kernel's page table,
// and enable paging.
void
kvminithart()
{
  w_satp(MAKE_SATP(kernel_pagetable)); // 设置内核顶级页表的地址到寄存器satp中
  sfence_vma(); // 刷新TLB；
}

// Return the address of the PTE in page table pagetable
// that corresponds to virtual address va.  If alloc!=0,
// create any required page-table pages.
//
// The risc-v Sv39 scheme has three levels of page-table
// pages. A page-table page contains 512 64-bit PTEs.
// A 64-bit virtual address is split into five fields:
//   39..63 -- must be zero.
//   30..38 -- 9 bits of level-2 index.
//   21..29 -- 9 bits of level-1 index.
//   12..20 -- 9 bits of level-0 index.
//    0..11 -- 12 bits of byte offset within the page.

/*
  找到虚拟地址第三页页表中页表项的地址；
  返回值：pte_t*,这是一个指针，指向虚拟地址在第三级页表中对应页表项的地址
  参数：
    pagetable: 这个是指向进程的顶级页表（第一级）的指针
    va: 虚拟地址
    alloc：标志位，表示查找过程中如果需要的中间页表，也就是第二级页表不存在时：
      alloc=0，不分配，直接返回0，表示分配失败
      alloc=1:分配一个新的物理页作为中间页表（第二级页表）
*/
pte_t *
walk(pagetable_t pagetable, uint64 va, int alloc)
{
  if(va >= MAXVA)
    panic("walk");

  for(int level = 2; level > 0; level--) {
    /*
      PX(level, va)：提取va中level级的页表项索引（表示页表中的第几个页表项），level=2表示L2,level=1表示L1
      &pagetable[PX(level, va)]：提取出页表中对应的页表项，&表示取地址
    */
    pte_t *pte = &pagetable[PX(level, va)]; 
    if(*pte & PTE_V) {
      pagetable = (pagetable_t)PTE2PA(*pte); //取出页表项中说明的物理地址，用于取出下一级页表的物理地址页号或者实际物理地址的页号
    } else {
      // 如果alloc=0,或者alloc=1,但是无法分配新的物理页表，则返回0，说明找不到虚拟地址对应的物理地址
      if(!alloc || (pagetable = (pde_t*)kalloc()) == 0)
        return 0;
      memset(pagetable, 0, PGSIZE);  // 二级页表不存在，这里从物理空间分配一个的二级页表
      *pte = PA2PTE(pagetable) | PTE_V; // 将物理地址转换为PTE页表项
      /*
        物理地址：物理页号(11-63)+页内偏移量（0-11）
        页表项：物理页号（10-63）+标志位（0-9）
        所以物理地址转页表项，就是先提取出物理页号（右移12位，
        同时清除偏移量，因为是按页对齐的，再左移10位，把物理页号放到10-63位上），
        最后再设置标志位，位运算，这样就将物理地址转换为了页表项。
      */
    }
  }
  return &pagetable[PX(0, va)]; // 取出L0索引对应的页表项
}

// Look up a virtual address, return the physical address,
// or 0 if not mapped.
// Can only be used to look up user pages.
uint64
walkaddr(pagetable_t pagetable, uint64 va)
{
  pte_t *pte;
  uint64 pa;

  if(va >= MAXVA)
    return 0;

  pte = walk(pagetable, va, 0);
  if(pte == 0)
    return 0;
  if((*pte & PTE_V) == 0)
    return 0;
  if((*pte & PTE_U) == 0)
    return 0;
  pa = PTE2PA(*pte);
  return pa;
}

// add a mapping to the kernel page table.
// only used when booting.
// does not flush TLB or enable paging.
void
kvmmap(uint64 va, uint64 pa, uint64 sz, int perm)
{
  if(mappages(kernel_pagetable, va, sz, pa, perm) != 0)
    panic("kvmmap");
}

// translate a kernel virtual address to
// a physical address. only needed for
// addresses on the stack.
// assumes va is page aligned.
uint64
kvmpa(uint64 va)
{
  uint64 off = va % PGSIZE;
  pte_t *pte;
  uint64 pa;
  
  pte = walk(kernel_pagetable, va, 0); // 返回第三级页表中页表项的地址
  if(pte == 0) // 如果pte等于0，说明为空指针，没有找到虚拟地址对应的物理地址；
    panic("kvmpa");
  if((*pte & PTE_V) == 0)
    panic("kvmpa");
  pa = PTE2PA(*pte);
  return pa+off;
}

// Create PTEs for virtual addresses starting at va that refer to
// physical addresses starting at pa. va and size might not
// be page-aligned. Returns 0 on success, -1 if walk() couldn't
// allocate a needed page-table page.
// 它的作用是将虚拟地址范围[va, va+size)映射到物理地址范围[pa, pa+size)，
// 并设置指定的访问权限
int
mappages(pagetable_t pagetable, uint64 va, uint64 size, uint64 pa, int perm)
{
  uint64 a, last;
  pte_t *pte;

  a = PGROUNDDOWN(va);
  last = PGROUNDDOWN(va + size - 1);
  for(;;){
    if((pte = walk(pagetable, a, 1)) == 0)
      return -1;
    if(*pte & PTE_V)
      panic("remap");
    *pte = PA2PTE(pa) | perm | PTE_V;
    if(a == last)
      break;
    a += PGSIZE;
    pa += PGSIZE;
  }
  return 0;
}

// Remove npages of mappings starting from va. va must be
// page-aligned. The mappings must exist.
// Optionally free the physical memory.
// 解除虚拟地址到物理地址的映射，具体是把该虚拟地址的第三级页表中的pte的值置为0，取消映射，
// 并通过do_free来决定要不要释放pte指向的真实物理地址。
void
uvmunmap(pagetable_t pagetable, uint64 va, uint64 npages, int do_free)
{
  uint64 a;
  pte_t *pte;

  if((va % PGSIZE) != 0)
    panic("uvmunmap: not aligned");

  for(a = va; a < va + npages*PGSIZE; a += PGSIZE){
    if((pte = walk(pagetable, a, 0)) == 0)
      panic("uvmunmap: walk");
    if((*pte & PTE_V) == 0)
      panic("uvmunmap: not mapped");
    if(PTE_FLAGS(*pte) == PTE_V)
      panic("uvmunmap: not a leaf");
    if(do_free){
      uint64 pa = PTE2PA(*pte);
      kfree((void*)pa);
    }
    *pte = 0;
  }
}

// 取消进程内核页表虚拟地址第三级页表到真实物理地址的映射
void
ukvmunmap(pagetable_t pagetable, uint64 va, uint64 npages)
{
  uint64 a;
  pte_t *pte;
  if((va%PGSIZE)!=0) 
    panic("uvmunmap: not aligned");
  for(a=va;a<va+npages*PGSIZE; a+=PGSIZE){
    if((pte=walk(pagetable, a, 0))==0)
      panic("ukvmunmap: walk");
    if((*pte & PTE_V)==0)
      panic("uvmvunmap: not mapped");
    if(PTE_FLAGS(*pte)==PTE_V) // 非叶子页表的pte只有PTE_V等于0；
      panic("uvmunmap: not a leaf");
    *pte = 0;
  }
}

// 令非叶子页表中的所有pte置为0，并释放所有页表所占用的物理地址
void
ukfreewalk(pagetable_t pagetable)
{
  for(int i=0;i<512;++i){
    pte_t pte = pagetable[i];
    if((pte & PTE_V) && (pte & (PTE_R | PTE_W | PTE_X))==0){
      // 满足这个判断条件，说明是非叶子页表
      uint64 child = PTE2PA(pte);
      ukfreewalk((pagetable_t)child);
      pagetable[i] = 0;
    }else if(pte&PTE_V){ // 由于叶子页表的pte已经在ukvmunmap中取消了，所以这里如果还存在有效的叶子页表pte，说明前面并没有取消；
      panic("ukfreewalk: leaf");
    }
  }
  kfree((void*)pagetable);
}

// 释放进程内核页表
void
freeprockvm(struct proc* p)
{
  pagetable_t k_pagetable = p->k_pagetable;
  // 按照分配的逆序来销毁映射，这里不回收物理地址
  /*
    为什么非要逆序销毁映射？ukvmunmap是销毁第三级页表到真实物理地址的映射
    第三级页表中每个页表项都代表不同的物理页，而这里都是以页为单位来销毁映射，
    也就是下面每一个ukvmunmap函数销毁的都是不同的页表项，逆序顺序感觉不影响吧
  */

  ukvmunmap(k_pagetable, p->kstack, PGSIZE/PGSIZE);
  ukvmunmap(k_pagetable, TRAMPOLINE, PGSIZE/PGSIZE);
  ukvmunmap(k_pagetable, (uint64)etext, (PHYSTOP-(uint64)etext)/PGSIZE);
  ukvmunmap(k_pagetable, KERNBASE, ((uint64)etext-KERNBASE)/PGSIZE);
  ukvmunmap(k_pagetable, PLIC, 0x400000/PGSIZE);
  ukvmunmap(k_pagetable, CLINT, 0x10000/PGSIZE);
  ukvmunmap(k_pagetable, VIRTIO0, PGSIZE/PGSIZE);
  ukvmunmap(k_pagetable, UART0, PGSIZE/PGSIZE);
  ukfreewalk(k_pagetable);
}
// create an empty user page table.
// returns 0 if out of memory.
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

// Load the user initcode into address 0 of pagetable,
// for the very first process.
// sz must be less than a page.
void
uvminit(pagetable_t pagetable, uchar *src, uint sz)
{
  char *mem;

  if(sz >= PGSIZE)
    panic("inituvm: more than a page");
  mem = kalloc();
  memset(mem, 0, PGSIZE);
  mappages(pagetable, 0, PGSIZE, (uint64)mem, PTE_W|PTE_R|PTE_X|PTE_U);
  memmove(mem, src, sz);
}

// Allocate PTEs and physical memory to grow process from oldsz to
// newsz, which need not be page aligned.  Returns new size or 0 on error.
uint64
uvmalloc(pagetable_t pagetable, uint64 oldsz, uint64 newsz)
{
  char *mem;
  uint64 a;

  if(newsz < oldsz)
    return oldsz;

  oldsz = PGROUNDUP(oldsz);
  for(a = oldsz; a < newsz; a += PGSIZE){
    mem = kalloc();
    if(mem == 0){
      uvmdealloc(pagetable, a, oldsz);
      return 0;
    }
    memset(mem, 0, PGSIZE);
    if(mappages(pagetable, a, PGSIZE, (uint64)mem, PTE_W|PTE_X|PTE_R|PTE_U) != 0){
      kfree(mem);
      uvmdealloc(pagetable, a, oldsz);
      return 0;
    }
  }
  return newsz;
}

// Deallocate user pages to bring the process size from oldsz to
// newsz.  oldsz and newsz need not be page-aligned, nor does newsz
// need to be less than oldsz.  oldsz can be larger than the actual
// process size.  Returns the new process size.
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

// Recursively free page-table pages.
// All leaf mappings must already have been removed.
// 释放页表的时候，要确保第三级页表的映射关系已经取消，然后迭代地把页表占用的物理地址给释放
void
freewalk(pagetable_t pagetable)
{
  // there are 2^9 = 512 PTEs in a page table.
  for(int i = 0; i < 512; i++){
    pte_t pte = pagetable[i];
    if((pte & PTE_V) && (pte & (PTE_R|PTE_W|PTE_X)) == 0){
      // this PTE points to a lower-level page table.
      uint64 child = PTE2PA(pte);
      freewalk((pagetable_t)child);
      pagetable[i] = 0;
    } else if(pte & PTE_V){
      panic("freewalk: leaf");
    }
  }
  kfree((void*)pagetable);
}

// Free user memory pages,
// then free page-table pages.
void
uvmfree(pagetable_t pagetable, uint64 sz)
{
  if(sz > 0)
    uvmunmap(pagetable, 0, PGROUNDUP(sz)/PGSIZE, 1);
  freewalk(pagetable);
}

// Given a parent process's page table, copy
// its memory into a child's page table.
// Copies both the page table and the
// physical memory.
// returns 0 on success, -1 on failure.
// frees any allocated pages on failure.
int
uvmcopy(pagetable_t old, pagetable_t new, uint64 sz)
{
  pte_t *pte;
  uint64 pa, i;
  uint flags;
  char *mem;

  for(i = 0; i < sz; i += PGSIZE){
    if((pte = walk(old, i, 0)) == 0)
      panic("uvmcopy: pte should exist");
    if((*pte & PTE_V) == 0)
      panic("uvmcopy: page not present");
    pa = PTE2PA(*pte);
    flags = PTE_FLAGS(*pte);
    if((mem = kalloc()) == 0)
      goto err;
    memmove(mem, (char*)pa, PGSIZE);
    if(mappages(new, i, PGSIZE, (uint64)mem, flags) != 0){
      kfree(mem);
      goto err;
    }
  }
  return 0;

 err:
  uvmunmap(new, 0, i / PGSIZE, 1);
  return -1;
}

// mark a PTE invalid for user access.
// used by exec for the user stack guard page.
void
uvmclear(pagetable_t pagetable, uint64 va)
{
  pte_t *pte;
  
  pte = walk(pagetable, va, 0);
  if(pte == 0)
    panic("uvmclear");
  *pte &= ~PTE_U;
}

// Copy from kernel to user.
// Copy len bytes from src to virtual address dstva in a given page table.
// Return 0 on success, -1 on error.
int
copyout(pagetable_t pagetable, uint64 dstva, char *src, uint64 len)
{
  uint64 n, va0, pa0;

  while(len > 0){
    va0 = PGROUNDDOWN(dstva);
    pa0 = walkaddr(pagetable, va0);
    if(pa0 == 0)
      return -1;
    n = PGSIZE - (dstva - va0);
    if(n > len)
      n = len;
    memmove((void *)(pa0 + (dstva - va0)), src, n);

    len -= n;
    src += n;
    dstva = va0 + PGSIZE;
  }
  return 0;
}

// Copy from user to kernel.
// Copy len bytes to dst from virtual address srcva in a given page table.
// Return 0 on success, -1 on error.
int
copyin(pagetable_t pagetable, char *dst, uint64 srcva, uint64 len)
{
  // uint64 n, va0, pa0;

  // while(len > 0){
  //   va0 = PGROUNDDOWN(srcva);
  //   pa0 = walkaddr(pagetable, va0);
  //   if(pa0 == 0)
  //     return -1;
  //   n = PGSIZE - (srcva - va0);
  //   if(n > len)
  //     n = len;
  //   memmove(dst, (void *)(pa0 + (srcva - va0)), n);

  //   len -= n;
  //   dst += n;
  //   srcva = va0 + PGSIZE;
  // }
  // return 0;
  return copyin_new(pagetable, dst, srcva, len);
}

// Copy a null-terminated string from user to kernel.
// Copy bytes to dst from virtual address srcva in a given page table,
// until a '\0', or max.
// Return 0 on success, -1 on error.
int
copyinstr(pagetable_t pagetable, char *dst, uint64 srcva, uint64 max)
{
  // uint64 n, va0, pa0;
  // int got_null = 0;

  // while(got_null == 0 && max > 0){
  //   va0 = PGROUNDDOWN(srcva);
  //   pa0 = walkaddr(pagetable, va0);
  //   if(pa0 == 0)
  //     return -1;
  //   n = PGSIZE - (srcva - va0);
  //   if(n > max)
  //     n = max;

  //   char *p = (char *) (pa0 + (srcva - va0));
  //   while(n > 0){
  //     if(*p == '\0'){
  //       *dst = '\0';
  //       got_null = 1;
  //       break;
  //     } else {
  //       *dst = *p;
  //     }
  //     --n;
  //     --max;
  //     p++;
  //     dst++;
  //   }

  //   srcva = va0 + PGSIZE;
  // }
  // if(got_null){
  //   return 0;
  // } else {
  //   return -1;
  // }
  return copyinstr_new(pagetable, dst, srcva, max);
}


static void vmprint_depth(pagetable_t pagetable, int depth){
  // 定义一个字符串数组，表示页表的级别
  static char* pagetable_depth[] = {
    "..", ".. ..", ".. .. .."
  };
  // 递归出口
  if(depth<1 || depth>3) return;

  // 遍历当前页表的所有pte，并打印出对应的信息
  for(int i=0;i<512;++i){
    // 判断pte是否有效
    pte_t pte = pagetable[i];
    if((pte & PTE_V)){
      // pte有效则打印
      printf("%s%d: pte %p pa %p\n", pagetable_depth[depth-1], i, pte, PTE2PA(pte));
      //如果为第一级页表或者第二级页表，那么只有PTE_V会被设置为1，其余标志位为0；
      if((pte & (PTE_W | PTE_X | PTE_R))==0){
        vmprint_depth((pagetable_t)PTE2PA(pte), depth+1);
      }
    }
  }
}


void
vmprint(pagetable_t pagetable)
{
  printf("page table %p\n", pagetable);
  vmprint_depth(pagetable, 1);
}

void
ukvmmap(pagetable_t kernel_pagetable, uint64 va, uint64 pa, uint64 sz, int perm)
{
  if(mappages(kernel_pagetable, va, PGSIZE, pa, perm)!=0)
    panic("ukvmapp");
}
pagetable_t
ukvminit()
{
  
  pagetable_t ukernel_pagetable = (pagetable_t) kalloc(); // 分配空闲物理内存，分配一页大小，4kb,存储内核页表
  if(ukernel_pagetable==0)
    return ukernel_pagetable;
  memset(ukernel_pagetable, 0, PGSIZE); // 把kernel_pagetable中的每一个字节的值都设置为0

  // uart registers
  // kvmmap第一个参数为虚拟地址，第二个参数为物理地址
  ukvmmap(ukernel_pagetable, UART0, UART0, PGSIZE, PTE_R | PTE_W); // 把虚拟地址UART0+PGSIZE直接映射到物理地址UART0+PGSIZE

  // virtio mmio disk interface
  ukvmmap(ukernel_pagetable, VIRTIO0, VIRTIO0, PGSIZE, PTE_R | PTE_W);

  // CLINT
  ukvmmap(ukernel_pagetable, CLINT, CLINT, 0x10000, PTE_R | PTE_W);

  // PLIC
  ukvmmap(ukernel_pagetable, PLIC, PLIC, 0x400000, PTE_R | PTE_W);

  // map kernel text executable and read-only.
  ukvmmap(ukernel_pagetable, KERNBASE, KERNBASE, (uint64)etext-KERNBASE, PTE_R | PTE_X);

  // map kernel data and the physical RAM we'll make use of.
  ukvmmap(ukernel_pagetable, (uint64)etext, (uint64)etext, PHYSTOP-(uint64)etext, PTE_R | PTE_W);

  // map the trampoline for trap entry/exit to
  // the highest virtual address in the kernel.
  ukvmmap(ukernel_pagetable, TRAMPOLINE, (uint64)trampoline, PGSIZE, PTE_R | PTE_X);
  return ukernel_pagetable;
}

/*
  pagetable: 进程用户页表
  k_pagetable: 进程内核页表
  u_begin: 用户空间的起始虚拟地址 
  u_end: 进程用户空间的结束虚拟地址
  首先从pagetable中提取出每一个虚拟地址叶子页表的页表项，获取该虚拟地址的物理地址，然后在kpagetable中建立起映射关系
*/
void
u2ukvmcopy(pagetable_t pagetable, pagetable_t kpagetable, uint64 u_begin, uint64 u_end){
  pte_t *pte, *k_pte; // pte指向用户页表项，k_pte指向内核页表项
  u_begin = PGROUNDUP(u_begin); // 找到当前地址的下一页虚拟页面的起始地址
  for(uint64 i=u_begin;i<u_end;i+=PGSIZE){
    if((pte = walk(pagetable, i, 0))==0){
      //如果该地址没有映射关系，则报错不存在
      panic("u2kvmcopy: user pte does note exit");
    }
    if((k_pte = walk(kpagetable, i, 1))==0){
      /*
        注意这里walk的alloc参数为1，因为我们正在往内核页表中添加用户空间的映射
        所以现在执行walk函数只是为了建立起页表之间的映射，如果内核顶级页表
        中的页表项无效，那么将为其分配一个二级页表，然后建立起该虚拟地址顶级页表到二级页表的映射
        ，然后建立起二级页表到三级页表的映射,并最终返回三级页表中的pte，但是并不填充值
      */
      panic("u2kvmcopy: k_pte walk failed");
    }
    uint64 pa = PTE2PA(*pte);
    uint flags = (PTE_FLAGS(*pte)) & (~PTE_U);
    *k_pte = PA2PTE(pa) | flags;
  }
}

