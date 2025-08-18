#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"
#include "kernel/param.h"

#define MAXLINE 512  // 最大输入行数
#define MAXARGS 32   // 每个命令最多接受的参数个数

// 自定义函数：手动分割字符串
int split(char *str, char *args[]) {
    int argc = 0;
    char *p = str;

    while (*p != '\0') {
        // 跳过空格
        while (*p == ' ' || *p == '\t') p++;

        if (*p == '\0') break;  // 结束条件，遇到字符串结尾

        args[argc++] = p;  // 记录当前参数的起始位置

        // 找到下一个空格或字符串结尾
        while (*p != '\0' && *p != ' ' && *p != '\t') p++;

        if (*p != '\0') {
            *p = '\0';  // 将空格替换为字符串结束符
            p++;  // 跳过空格，准备处理下一个参数
        }

        if (argc >= MAXARGS) break;  // 如果参数个数过多，停止处理
    }
    return argc;
}

int main(int argc, char *argv[]) {
    // 从标准输入读取数据
    char stdIn[MAXLINE];
    int size = read(0, stdIn, sizeof stdIn);
    
    // 计算行数
    int line = 0;
    for (int k = 0; k < size; ++k) {
        if (stdIn[k] == '\n') {
            ++line;
        }
    }

    // 存储每行数据
    char output[line][64];
    int i = 0, j = 0;

    // 将每行数据存储到 output 数组中
    for (int k = 0; k < size; ++k) {
        output[i][j++] = stdIn[k];
        if (stdIn[k] == '\n') {
            output[i][j - 1] = 0;  // 用 0 结束字符串，去掉换行符
            ++i;  // 继续保存下一行数据
            j = 0;
        }
    }

    // 将数据分行拼接到 argv[2] 后，并运行
    char *arguments[MAXARGS];
    int k = 0;

    // 将原命令（argv[1]）传入
    for (j = 0; j < argc - 1; ++j) {
        arguments[j] = argv[1 + j];
        ++k;
    }

    // 按行处理每个输入
    for (i = 0; i < line; ++i) {
        // 使用自定义的 split 函数将每行按空格分割
        split(output[i], arguments + k); // 传递 arguments[k] 作为存储地址

        // 执行命令
        if (fork() == 0) {
            exec(argv[1], arguments);
            exit(0);
        }

        wait(0);  // 等待子进程执行完毕
    }

    exit(0);
}
