#include "kernel/types.h"
#include "kernel/fs.h"
#include "kernel/stat.h"
#include "user/user.h"

void find(char* path, char* filename){
    // 遍历path下面的所有目录，如果存在名为filename的文件，则打印出其路径
    char buf[512], *p;
    int fd, fd1;
    struct dirent de;
    struct stat st, st1; 
    if((fd=open(path, 0))<0){ // 以只读模式打开path路径
        fprintf(2, "find: can't open path\n");
        close(fd);
        exit(0);
    }
    // 获取文件元信息
    if(fstat(fd, &st)<0){
        fprintf(2, "find: can't get fd's state\n");
        close(fd);
        exit(0);
    }
    // 对打开的路径的文件类型进行判断，如果为文件，那么则报错退出
    // 如果为目录，则判断该目录下所有目录和本身目录是否含有filename，有则打印路径
    switch(st.type){
        case T_FILE:
            fprintf(2, "find: path is a file, but need a directory\n");
            exit(0);
        case T_DIR: // 为目录，则进行递归查找；
            if(strlen(path) + 1 + DIRSIZ + 1 > sizeof(buf)){
                printf("ls: path too long\n");
                break;
            }
            strcpy(buf, path); // 复制path到buf
            p = buf+strlen(buf);
            *p++ = '/';
            while((read(fd, &de, sizeof(de))==sizeof(de))){
                if(de.inum==0){ // id.inum==0， 说明这个目录里面是空的
                    continue;
                }
                // 不遍历.和..，即当前目录和上一级目录
                if(!strcmp(de.name, ".") || !strcmp(de.name, "..")){
                    continue;
                }
                memmove(p, de.name, DIRSIZ);
                p[DIRSIZ]=0;
                
                // 接着对该目录下的所有文件（包含目录进行判断）
                if((fd1=open(buf, 0))>0){
                    if(fstat(fd1, &st1)>=0){
                        switch(st1.type){
                            case T_FILE:
                                if(!strcmp(de.name, filename)){
                                    printf("%s\n", buf);
                                }
                                close(fd1);
                                break;
                            case T_DIR:
                                close(fd1);
                                find(buf, filename);
                                break;
                            default:
                                close(fd1);
                                break;
                        }
                    }else{
                        close(fd1);
                    }
                }
            }


    }
    close(fd);
}

int main(int argc, char* argv[]){
    if(argc!=3){
        fprintf(2, "Usage: find path filename\n");
        exit(0);
    }
    find(argv[1], argv[2]);
    exit(0);
}