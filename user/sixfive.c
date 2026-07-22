#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

// 判定字符是否为分隔符
int
is_delim(char c)
{
  // 包含空格、减号、回车、换行、制表符、点、斜杠、逗号
  return (strchr("- \r\t\n./,", c) != 0);
}

void
solve(int fd)
{
  char c;
  long long val = 0;
  int has_digit = 0; // 标记当前是否正在读取一个数字

  while(read(fd, &c, 1) > 0){
    if(c >= '0' && c <= '9'){
      val = val * 10 + (c - '0');
      has_digit = 1;
    } else if(is_delim(c)){
      if(has_digit){
        if(val % 5 == 0 || val % 6 == 0){
          printf("%d\n", (int)val);
        }
        val = 0;
        has_digit = 0;
      }
    }
  }
  // 文件末尾是隐式分隔符，需要对最后一个数字进行收尾判断
  if(has_digit){
    if(val % 5 == 0 || val % 6 == 0){
      printf("%d\n", (int)val);
    }
  }
}

int
main(int argc, char *argv[])
{
  int fd;

  if(argc < 2){
    // 如果没有参数，从标准输入读取
    solve(0);
    exit(0);
  }

  for(int i = 1; i < argc; i++){
    if((fd = open(argv[i], 0)) < 0){
      fprintf(2, "sixfive: cannot open %s\n", argv[i]);
      exit(1);
    }
    solve(fd);
    close(fd);
  }
  exit(0);
}