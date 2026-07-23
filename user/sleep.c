#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

int
main(int argc, char *argv[])
{
  // 1. 检查参数是否合法
  if(argc < 2){
    fprintf(2, "Usage: sleep <ticks>\n");
    exit(1);
  }

  // 2. 将参数转换为整数
  int ticks = atoi(argv[1]);
  if(ticks < 0){
    fprintf(2, "Error: ticks must be non-negative\n");
    exit(1);
  }

  // 3. 直接调用 pause 并传入 ticks 数量
  pause(ticks);

  exit(0);
}