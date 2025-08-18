#include "kernel/types.h"
#include "user/user.h"

int main(int argc, char* argv[]){
    char buf[] = {'6'};
    /*
        fd1-->parent; fd2->child;
        parent往fd1[1]发送数据，child从fd1[0]读取数据
        child往fd2[1]发送数据，parent从fd2[0]读取数据
    */
    int fd1[2], fd2[2]; 
    pipe(fd1);
    pipe(fd2);
    if(fork()==0){
        // 子进程
        // child从fd1[0]读取数据,需要把fd1[1]管道写端关闭；
        close(fd1[1]);
        read(fd1[0], buf, 1); // 通过fd1读端把fd1管道中的内容读取到buf中。

        printf("%d: received ping\n", getpid());

        // child往fd2[1]发送数据，需要把fd2[0]给关闭；
        close(fd2[0]);
        write(fd2[1], buf, 1); // 通过fd2写端把buf中的内容读取到fd2管道的缓冲区中。
        exit(0);
    }else{
        // 父进程
        // parent往fd1[1]发送数据，需要把fd1[0]给关闭，因为写入数据的时候，应该停止读取；
        close(fd1[0]);
        write(fd1[1], buf, 1);

        // parent从fd2[0]读取数据，需要把fd2[1]写端关闭
        close(fd2[1]);
        read(fd2[0], buf, 1);
        printf("%d: received pong\n", getpid());
        exit(0);
    }
}