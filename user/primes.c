#include "kernel/types.h"
#include "user/user.h"

#define SIZE 35
void recur_sieve(int p[2]){ // 把文件描述符作为参数，该文件描述符指向管道
    int prime, num;
    int p1[2];
    if (close(0) == -1) {
        fprintf(2, "error: failed to close p1[1]\n");
        exit(1);
    }
    dup(p[0]); //复用文件描述符0；把p管道的读端绑定文件描述符0；
    close(p[0]); //关闭p[0]的文件描述符，还剩文件描述符0可以从p管道中读取数据；
    close(p[1]);// 关闭p[1]的文件描述符，无法往p管道中写数据，防止从p中读数时被堵塞
    if(read(0, &prime, 4)){
        printf("prime: %d\n", prime); // 打印父进程管道的第一个数
        pipe(p1);
        if(fork()==0){ // child
            recur_sieve(p1);
        }else{
            while(read(0, &num, 4)){ // 父进程继续筛选不能被当前质数整除的数，我称之为质数侯选数
                if(num%prime!=0){
                    write(p1[1], &num, 4); //把质数侯选数写入管道p1中
                }
            }
            // close(p1[1]); // 关闭父进程的写端，不然子进程读取管道的时候，管道读端会堵塞；
            if (close(p1[1]) == -1) {
                fprintf(2, "error: failed to close p1[1]\n");
                exit(1);
            }

            wait(0);
        } 
    }
    exit(0);
}
int main(int argc, char* argv[]){
    int p[2];
    pipe(p);
    for(int i=2;i<SIZE+1;i++){
        write(p[1], &i, 4);
    }
    if(fork()==0){
        recur_sieve(p); //传递的数组，其实就是传递的地址
    }else{
        if (close(p[1]) == -1) {
            fprintf(2, "error: failed to close p1[1]\n");
            exit(1);
        }
        wait(0);
    } 
    exit(0);
}
