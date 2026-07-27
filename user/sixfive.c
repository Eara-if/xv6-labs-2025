#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/fcntl.h"
#include "user/user.h"

// 题目要求的分隔符集合：" -\r\t\n./,"
const char *seps = " -\r\t\n./,";

int
is_sep(char c)
{
  return strchr(seps, c) != 0;
}

void
process_file(int fd)
{
  char c;
  int in_number = 0;
  int num = 0;

  while (read(fd, &c, 1) > 0) {
    if (c >= '0' && c <= '9') {
      if (!in_number) {
        in_number = 1;
        num = c - '0';
      } else {
        num = num * 10 + (c - '0');
      }
    } else if (is_sep(c)) {
      if (in_number) {
        if (num % 5 == 0 || num % 6 == 0) {
          printf("%d\n", num);
        }
        in_number = 0;
        num = 0;
      }
    } else {
      // 非数字且非合法分隔符（如果有其他未知字符），也作为隐式分隔符处理
      if (in_number) {
        if (num % 5 == 0 || num % 6 == 0) {
          printf("%d\n", num);
        }
        in_number = 0;
        num = 0;
      }
    }
  }

  // 文件末尾 (EOF) 是隐式分隔符，处理最后一个数字
  if (in_number) {
    if (num % 5 == 0 || num % 6 == 0) {
      printf("%d\n", num);
    }
  }
}

int
main(int argc, char *argv[])
{
  if (argc < 2) {
    fprintf(2, "Usage: sixfive file1 [file2 ...]\n");
    exit(1);
  }

  for (int i = 1; i < argc; i++) {
    int fd = open(argv[i], O_RDONLY);
    if (fd < 0) {
      fprintf(2, "sixfive: cannot open %s\n", argv[i]);
      continue;
    }
    process_file(fd);
    close(fd);
  }

  exit(0);
}