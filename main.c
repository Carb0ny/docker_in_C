#define _GNU_SOURCE

#include <sched.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <errno.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>

#define STACK_SIZE (1024 * 1024)

void write_file(const char* path, const char* buf){
    int fd = open(path, O_WRONLY|O_APPEND);
    if(fd == -1)
    {
        perror("open");
        return;
    }
    write(fd, (void*)buf, sizeof(buf));
    close(fd);
}


int child_func(void *arg) {
    // 确保挂载命名空间相互隔离 (防止影响宿主机)
    if (mount(NULL, "/", NULL, MS_PRIVATE | MS_REC, NULL) == -1) {
        perror("mount private /");
        exit(EXIT_FAILURE);
    }

    // 设置新的根目录 (确保宿主机存在 /home/rootfs 目录并包含基本的文件系统结构)
    if (chroot("/home/rootfs") == -1) {
        perror("chroot (确保存在 /home/rootfs)");
        exit(EXIT_FAILURE);
    }
    if (chdir("/") == -1) {
        perror("chdir");
        exit(EXIT_FAILURE);
    }

    // 挂载必要的文件系统
    // 注意: 目标目录如 /proc, /sys 等需要在修改 chroot 后的 rootfs 中存在
    if (mount("proc", "/proc", "proc", 0, "") == -1) {
        perror("mount /proc");
        exit(EXIT_FAILURE);
    }
    if (mount("sysfs", "/sys", "sysfs", 0, "") == -1) {
        perror("mount /sys");
    }
    if (mount("tmpfs", "/tmp", "tmpfs", 0, "") == -1) {
        perror("mount /tmp");
    }
    
    // apt 等工具依赖 /dev/null, /dev/random 等设备节点，因此需要挂载 devtmpfs
    if (mount("devtmpfs", "/dev", "devtmpfs", 0, "") == -1) {
        perror("mount /dev");
        // 允许静默失败，因为部分系统可能不允许非 init 进程随意挂载 devtmpfs
        // 也可以选择使用 bind mount: mount("/dev", "/home/rootfs/dev", NULL, MS_BIND, NULL); (需在 chroot 前)
    }

    // 替换当前的进程，启动 shell
    char *argv[] = {"/bin/bash", NULL};
    execv("/bin/bash", argv);
    printf("This should never be printed if execv succeeds.\n");
    // 如果 execv 失败
    perror("execv /bin/bash");
    exit(EXIT_FAILURE);
}

int main() {
    char *stack;
    char *stack_top;

    stack = malloc(STACK_SIZE);
    if (!stack) {
        perror("malloc");
        exit(EXIT_FAILURE);
    }
    
    // 栈在多数架构上向下增长，传递的是栈顶的地址
    stack_top = stack + STACK_SIZE;

    // CLONE_NEWPID: 进程号隔离
    // CLONE_NEWNS: 挂载点隔离
    // SIGCHLD: 子进程退出时发送信号给父进程，保证 waitpid 能捕获
    pid_t pid = clone(child_func, stack_top, CLONE_NEWPID | CLONE_NEWNS | SIGCHLD, NULL);
    
    if (pid == -1) {
        perror("clone");
        free(stack);
        exit(EXIT_FAILURE);
    }
    char pid_str[16];
    sprintf(pid_str, "%d", pid);
    system("sudo mkdir -p /sys/fs/cgroup/my_container");
    write_file("/sys/fs/cgroup/my_container/cgroup.procs", pid_str);
    write_file("/sys/fs/cgroup/my_container/memory.max", "104857600");
    write_file("/sys/fs/cgroup/my_container/cpu.max", "10000 100000");
    // 父进程等待子进程退出
    if (waitpid(pid, NULL, 0) == -1) {
        perror("waitpid");
    }

    printf("Container exited.\n");
    free(stack);
    return 0;
}
