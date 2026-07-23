#include "kernel/types.h"
#include "user/user.h"
#include "kernel/fcntl.h"

void
memdump(char *fmt, char *data)
{
  for(int i = 0; fmt[i] != '\0'; i++){
    char flag = fmt[i];
    
    // 改为小写 i (4 字节整型)
    if(flag == 'i'){
      int val = *(int*)data;
      printf("%d\n", val);
      data += 4;
    } 
    // 改为小写 p (8 字节十六进制指针/数值)
// 处理 p (8 字节十六进制数值，不要带 0x)
    else if(flag == 'p'){
      uint64 val = *(uint64*)data;
      // 使用 %lx 替代 %p，避免输出 0x 前缀
      printf("%lx\n", val);
      data += 8;
    }
    // 改为小写 h (2 字节 short)
    else if(flag == 'h'){
      short val = *(short*)data;
      printf("%d\n", val);
      data += 2;
    } 
    // 改为小写 c (1 字节 char)
    else if(flag == 'c'){
      char val = *data;
      printf("%c\n", val);
      data += 1;
    } 
    // 改为小写 s (8 字节字符串指针)
    else if(flag == 's'){
      char *str_ptr = *(char**)data;
      printf("%s\n", str_ptr);
      data += 8;
    } 
    // 保持大写 S (打印剩余所有字节直到 \0)
    else if(flag == 'S'){
      printf("%s\n", data);
      break; 
    }
  }
}

int
main(int argc, char *argv[])
{
  if(argc == 1){
    printf("Example 1:\n");
    int a[2] = { 61810, 2025 };
    memdump("ii", (char*) a);
    
    printf("Example 2:\n");
    memdump("S", "a string");
    
    printf("Example 3:\n");
    char *s = "another";
    memdump("s", (char *) &s);

    struct sss {
      char *ptr;
      int num1;
      short num2;
      char byte;
      char bytes[8];
    } example;
    
    example.ptr = "hello";
    example.num1 = 1819438967;
    example.num2 = 100;
    example.byte = 'z';
    strcpy(example.bytes, "xyzzy");
    
    printf("Example 4:\n");
    memdump("pihcS", (char*) &example);
    
    printf("Example 5:\n");
    memdump("sccccc", (char*) &example);
  } else if(argc == 2){
    // format in argv[1], up to 512 bytes of data from standard input.
    char data[512];
    int n = 0;
    memset(data, '\0', sizeof(data));
    while(n < sizeof(data)){
      int nn = read(0, data + n, sizeof(data) - n);
      if(nn <= 0)
        break;
      n += nn;
    }
    memdump(argv[1], data);
  } else {
    printf("Usage: memdump [format]\n");
    exit(1);
  }
  exit(0);
}
