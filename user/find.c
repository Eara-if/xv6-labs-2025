#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"
#include "kernel/fs.h"
#include "kernel/param.h"

// 获取路径中的文件名部分 (例如 "a/b/c" -> "c")
char*
fmtname(char *path)
{
  char *p;
  // 从后往前找第一个 '/'
  for(p=path+strlen(path); p >= path && *p != '/'; p--)
    ;
  p++;
  return p;
}

// 处理查找到的文件：打印或者执行 -exec 命令
void
match_file(char *path, int argc, char *argv[])
{
  // 检查是否有 -exec 参数
  // 假设格式为: find . target -exec cmd
  // argv[1] 是 path, argv[2] 是 target
  int has_exec = 0;
  int exec_idx = -1;

  for(int i = 3; i < argc; i++) {
    if(strcmp(argv[i], "-exec") == 0) {
      has_exec = 1;
      exec_idx = i;
      break;
    }
  }

  if(!has_exec) {
    // 默认行为：只打印路径
    printf("%s\n", path);
  } else {
    // -exec 行为：fork 并 exec 程序 "cmd path"
    // 组合出新的参数数组，例如: argv[exec_idx+1], path, 0
    // 确保命令和参数不超过 MAXARG
    char *cmd = argv[exec_idx + 1];
    char *new_argv[MAXARG];
    
    int new_argc = 0;
    new_argv[new_argc++] = cmd;
    
    // 把 -exec 后面所有的后续参数也传过去 (如果存在的话，例如 echo hi 中的 hi)
    for(int i = exec_idx + 2; i < argc; i++) {
      new_argv[new_argc++] = argv[i];
    }
    // 最后把当前找到的文件路径追加为最后一个参数
    new_argv[new_argc++] = path;
    new_argv[new_argc] = 0; // 以 NULL 结尾

    int pid = fork();
    if(pid < 0) {
      printf("find: fork failed\n");
      exit(1);
    }
    if(pid == 0) {
      exec(cmd, new_argv);
      printf("find: exec %s failed\n", cmd);
      exit(1);
    } else {
      wait(0); // 父进程等待子进程命令执行完毕
    }
  }
}

void
find(char *path, int argc, char *argv[])
{
  char buf[512], *p;
  int fd;
  struct dirent de;
  struct stat st;
  char *target = argv[2]; // 要查找的目标文件名

  if((fd = open(path, 0)) < 0){
    fprintf(2, "find: cannot open %s\n", path);
    return;
  }

  if(fstat(fd, &st) < 0){
    fprintf(2, "find: cannot stat %s\n", path);
    close(fd);
    return;
  }

  switch(st.type){
  case T_DEVICE:
  case T_FILE:
    // 如果当前路径本身就是一个文件，且文件名与目标匹配，处理它
    if(strcmp(fmtname(path), target) == 0){
      match_file(path, argc, argv);
    }
    break;

  case T_DIR:
    // 如果路径超长，防止缓冲区溢出
    if(strlen(path) + 1 + DIRSIZ + 1 > sizeof buf){
      printf("find: path too long\n");
      break;
    }
    strcpy(buf, path);
    p = buf+strlen(buf);
    *p++ = '/';

    // 循环读取目录项
    while(read(fd, &de, sizeof(de)) == sizeof(de)){
      if(de.inum == 0)
        continue;
      
      // 不要递归进 "." 和 ".."，否则会陷入死循环
      if(strcmp(de.name, ".") == 0 || strcmp(de.name, "..") == 0)
        continue;

      // 拼接子路径
      memmove(p, de.name, DIRSIZ);
      p[DIRSIZ] = 0; // 截断保证安全

      // 获取子路径的状态
      if(stat(buf, &st) < 0){
        printf("find: cannot stat %s\n", buf);
        continue;
      }

      if(st.type == T_DIR) {
        // 如果是子目录，先检查这个目录本身是否叫这个名字 (针对目录匹配)
        if(strcmp(de.name, target) == 0) {
          match_file(buf, argc, argv);
        }
        // 递归下降查找
        find(buf, argc, argv);
      } else if(st.type == T_FILE) {
        // 如果是文件，匹配文件名
        if(strcmp(de.name, target) == 0) {
          match_file(buf, argc, argv);
        }
      }
    }
    break;
  }
  close(fd);
}

int
main(int argc, char *argv[])
{
  if(argc < 3){
    fprintf(2, "Usage: find <path> <target> [-exec cmd ...]\n");
    exit(1);
  }

  find(argv[1], argc, argv);
  exit(0);
}