// Mutual exclusion lock.
struct spinlock {
  uint locked;       // Is the lock held?

  // For debugging:
  char *name;        // Name of lock.
  struct cpu *cpu;   // The cpu holding the lock.
#ifdef LAB_LOCK
  int nts;
  int n;
#endif
};

#ifdef LAB_LOCK
// Read-write spinlock
struct rwspinlock {
  struct spinlock lk;   // 内部互斥自旋锁，保护下面的状态变量
  int read_cnt;         // 当前正在读取的 reader 数量
  int writer;           // 当前是否有 writer 持有锁 (0 或 1)
  int waiting_writers;  // 当前正在等待获取锁的 writer 数量
  char *name;           // 锁的名字
};

#endif
