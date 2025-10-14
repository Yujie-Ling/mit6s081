struct buf {
  int valid;   // has data been read from disk?
  int disk;    // does disk "own" buf?
  uint dev; // 标志哪块磁盘
  uint blockno;
  struct sleeplock lock;
  uint refcnt;
  uint lastuse;
  struct buf *prev; // LRU cache list
  struct buf *next;
  uchar data[BSIZE];
};

