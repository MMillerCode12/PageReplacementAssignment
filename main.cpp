#include <iostream>
#include <unistd.h>
#include <sys/ptrace.h>
#include <sys/wait.h>
#include <sys/errno.h>
#include <sys/user.h>
#include <linux/ptrace.h>
#include <cstdint>

int main(int argc, char* argv[]) {
    
    std::string policy = "fifo";
    int pageAlloc = 10;
    bool quiet = false;
    bool verbose = false;
    int programStart = 0;
    int currentIndex = 1;
    
    while (currentIndex != nullptr && argv[currentIndex] != nullptr) {
        switch (argv[currentIndex]) {
            case "-p":
                policy = argv[currentIndex + 1];
                currentIndex += 2;
                break;
            case "-n":
                pageAlloc = std::stoi(argv[currentIndex + 1]);
                currentIndex += 2;
                break;
            case "-q":
                quiet = true;
                currentIndex += 1;
                break;
            case "-v":
                verbose = true;
                currentIndex += 1;
                break;
            default:
                programStart = currentIndex;
                currentIndex = nullptr; // exit loop
                break;
        }
    }
    
    
    
    
    pid_t ch_pid = fork();
    if (ch_pid == 0) {
        // Tell parent to trace this process
        ptrace(static_cast<__ptrace_request>(PTRACE_TRACEME), getpid(), nullptr, nullptr);
        raise(SIGSTOP); // stop myself so the parent can start tracing
        char *args[] = {"./short-loop", NULL};
        execvp(args[0], args);
    } else {
        // Wait for the child to stop before starting to trace its system calls
        wait(nullptr);
        perror("After first wait in parent");
        ptrace((__ptrace_request) PTRACE_SETOPTIONS, ch_pid, nullptr, PTRACE_O_TRACESYSGOOD);
        perror("After PTRACE_SETOPTIONS");
        // Start tracing at the (first) system call of the child process
        ptrace((__ptrace_request) PTRACE_SINGLESTEP, ch_pid, nullptr, nullptr);
        perror("After PTRACE_SYSCALL");

        long pageSize = sysconf(_SC_PAGESIZE);

        while(true) {
            pid_t who = wait(nullptr);
            if (errno)
                perror("After parent wait in loop");
            if (who == -1 || errno) break;
            
            struct user_regs_struct regs;

            ptrace((__ptrace_request) PTRACE_GETREGS, ch_pid, sizeof(regs), &regs);
            if (errno)
                perror("After GETREGS");

            uint64_t address = regs.rip;
            uint64_t pageNumber = address / pageSize; 
            std::cout << "Page Number: " << pageNumber << std::endl;

            std::cout << std::hex << regs.rip << std::dec << std::endl;

            // Continue tracing to the next system call of the child process
            ptrace((__ptrace_request) PTRACE_SINGLESTEP, ch_pid, nullptr, nullptr);
        }

        std::cout << "From Parent" << std::endl;
    }
    return 0;
}