// Physical memory allocator, for user processes,
// kernel stacks, page-table pages,
// and pipe buffers. Allocates whole 4096-byte pages.

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "riscv.h"
#include "defs.h"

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

struct {
  struct spinlock lock;
  int cnt[PHYSTOP/PGSIZE];
} mem_ref;

void
kinit()
{
  initlock(&kmem.lock, "kmem");
  initlock(&mem_ref.lock, "mem_ref");
  freerange(end, (void*)PHYSTOP);
}

void
freerange(void *pa_start, void *pa_end)
{
  char *p;
  p = (char*)PGROUNDUP((uint64)pa_start);
  for(; p + PGSIZE <= (char*)pa_end; p += PGSIZE){
    mem_ref.cnt[(uint64)p/PGSIZE]=1;
    kfree(p);
  }
}

// Free the page of physical memory pointed at by v,
// which normally should have been returned by a
// call to kalloc().  (The exception is when
// initializing the allocator; see kinit above.)
void
kfree(void *pa)
{
  struct run *r;

  if(((uint64)pa % PGSIZE) != 0 || (char*)pa < end || (uint64)pa >= PHYSTOP)
    panic("kfree");

  // 获得mem_ref中的自旋锁
  acquire(&mem_ref.lock);

  // 如果引用计数变为0，那么回收物理页面，否则不用管
  --mem_ref.cnt[(uint64)pa/PGSIZE];
  // 对mem_ref自旋锁的操作完毕，马上释放锁，避免其他需要该自旋锁的cpu一直等待
  release(&mem_ref.lock);
  if(mem_ref.cnt[(uint64)pa/PGSIZE]==0){
    // Fill with junk to catch dangling refs.
    memset(pa, 1, PGSIZE);

    r = (struct run*)pa;

    acquire(&kmem.lock);
    r->next = kmem.freelist;
    kmem.freelist = r;
    release(&kmem.lock);
  }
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
  if(r){
    kmem.freelist = r->next;
    // 将mem_ref对应的计数设置为1；
    acquire(&mem_ref.lock);
    mem_ref.cnt[(uint64)r/PGSIZE]=1;
    release(&mem_ref.lock);
  }
  release(&kmem.lock);

  if(r)
    memset((char*)r, 5, PGSIZE); // fill with junk
  return (void*)r;
}

void kaaddrefcnt(void* pa){
  acquire(&mem_ref.lock);
  mem_ref.cnt[(uint64)pa/PGSIZE]++;
  release(&mem_ref.lock);
}
int cowpage(pagetable_t pagetable, uint64 va) {
  if(va >= MAXVA)
    return -1;
  pte_t* pte = walk(pagetable, va, 0);
  if(pte == 0)
    return -1;
  if((*pte & PTE_V) == 0)
    return -1;
  return (*pte & PTE_COW ? 0 : -1);
}
void* cowalloc(pagetable_t pagetable, uint64 va){
  if(va%PGSIZE!=0) return 0;
  uint64 pa = walkaddr(pagetable, (uint64)va); // 找到cow的物理页面；
  pte_t* pte = walk(pagetable, (uint64)va, 0); // 找到cow页面的pte；
  // 如果该pa物理页面的引用数只有一个，那么我们直接把其pte的PTE_W设置为1， 将PTE_COW设置为0
  acquire(&mem_ref.lock);
  uint64 mem_ref_cnt = mem_ref.cnt[(uint64)pa/PGSIZE];
  release(&mem_ref.lock);
  if(mem_ref_cnt==1){
    *pte = (*pte | PTE_W) & ~PTE_COW; // 设置权限位
    return (void*)pa;
  }else{
    uint64 new_pa;
    new_pa = (uint64)kalloc(); // 分配新物理页面
    // 将就物理页面的内容复制到新的物理页面
    memmove((void*)new_pa, (void*)pa, PGSIZE);
    // 为虚拟地址和新物理页面建立起映射
    *pte = *pte & ~PTE_V; // 在调用mappages前，将pte设置为无效，不然mappages函数会因为remap崩溃
    if(mappages(pagetable, (uint64)va, PGSIZE, (uint64)new_pa, (PTE_FLAGS(*pte)|PTE_W)&~PTE_COW)!=0){
      // 结果不等于0， 表明映射失败
      kfree((void*)new_pa); // 映射失败，收回刚刚分配的物理页面
      *pte = *pte | PTE_V;
      return 0;
    }
    // 映射成功
    kfree((void*)pa); // 对原物理页面引用数量减1；
    return (void*)new_pa;
  }
}

// 返回现有pa对应物理页面的引用计数
int krefcnt(void* pa){
  return mem_ref.cnt[(uint64)pa/PGSIZE];
}

// 增加内存的引用计数
int kaddrefcnt(void* pa){
  if(((uint64)pa%PGSIZE)!=0 || (char*)pa<end || (uint64)pa>PHYSTOP) return -1;
  acquire(&mem_ref.lock);
  ++mem_ref.cnt[(uint64)pa/PGSIZE];
  release(&mem_ref.lock);
  return 0;
}
