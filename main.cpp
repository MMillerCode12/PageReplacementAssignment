#include <iostream>
#include <unistd.h>
#include <sys/ptrace.h>
#include <sys/wait.h>
#include <sys/errno.h>
#include <sys/user.h>
#include <linux/ptrace.h>
#include <cstdint>
#include <vector>
#include <algorithm>
#include <string>

struct Frame {
    uint64_t pageNumber;
    uint64_t frequency;
    bool referenced;
};

bool fifo(std::vector<Frame>& frames, uint64_t pageNumber, int pageAlloc) {
    
    for (int i = 0; i < frames.size(); i++) {
        if (frames[i].pageNumber == pageNumber) {
            return false; 
        }
    }
    
    if (frames.size() < pageAlloc) {
        frames.push_back({pageNumber, 0, false});
    } else {
        frames.erase(frames.begin());
        frames.push_back({pageNumber, 0, false});
    }

    return true;
}

bool lru(std::vector<Frame>& frames, uint64_t pageNumber, int pageAlloc) {

    for (int i = 0; i < frames.size(); i++) {
        if (frames[i].pageNumber == pageNumber) {
            frames.erase(frames.begin() + i);
            frames.push_back({pageNumber, 0, false});
            
            return false; 
        }
    }

    if (frames.size() < pageAlloc) {
        frames.push_back({pageNumber, 0, false});
    } else {
        frames.erase(frames.begin());
        frames.push_back({pageNumber, 0, false});
    }

    return true;
}

bool clockPolicy(std::vector<Frame>& frames, uint64_t pageNumber, int pageAlloc, int& clockHand) {

    for (int i = 0; i < frames.size(); i++) {
        if (frames[i].pageNumber == pageNumber) {
            frames[i].referenced = true;
            return false; 
        }
    }

    if (frames.size() < pageAlloc) {
        frames.push_back({pageNumber, 0, false});
    } else {
        while (true) {
            if (!frames[clockHand].referenced) {
                frames[clockHand] = {pageNumber, 0, false};
                clockHand = (clockHand + 1) % pageAlloc;
                break;
            } else {
                frames[clockHand].referenced = false;
                clockHand = (clockHand + 1) % pageAlloc;
            }
        }
    }

    return true;


}

bool lfu(std::vector<Frame>& frames, uint64_t pageNumber, int pageAlloc) {
    
    for (int i = 0; i < frames.size(); i++) {
        if (frames[i].pageNumber == pageNumber) {
            frames[i].frequency++;
            return false; 
        }
    }

    if (frames.size() < pageAlloc) {
        frames.push_back({pageNumber, 1, false});
    } else {
        int replacementIndex = 0;
        int lowestFrequency = frames[0].frequency;

        for (int i = 1; i < frames.size(); i++) {
            if (frames[i].frequency < lowestFrequency) {
                lowestFrequency = frames[i].frequency;
                replacementIndex = i;
            }
        }

        frames[replacementIndex] = {pageNumber, 1, false};
    }

    return true;
}

int main(int argc, char* argv[]) {
    
    std::string policy = "fifo";
    int pageAlloc = 10;
    bool quiet = false;
    bool verbose = false;
    int programStart = 0;
    int currentIndex = 1;
    std::vector<Frame> frames;
    
    while (currentIndex != -1 && argv[currentIndex] != nullptr) {
        if (std::string(argv[currentIndex]) == "-p") {
            policy = argv[currentIndex + 1];
            currentIndex += 2;
        } else if (std::string(argv[currentIndex]) == "-n") {
            pageAlloc = std::stoi(argv[currentIndex + 1]);

            if (pageAlloc <= 0) {
                perror("Page allocation must be a positive integer");
                return 1;
            }

            currentIndex += 2;
        } else if (std::string(argv[currentIndex]) == "-q") {
            quiet = true;
            currentIndex += 1;
        } else if (std::string(argv[currentIndex]) == "-v") {
            verbose = true;
            currentIndex += 1;
        } else {
            programStart = currentIndex;
            currentIndex = -1; // exit loop
        }
    }

    frames.reserve(pageAlloc);

    int memRefs = 0;
    int pgFaults = 0;
    int clockHand = 0;
    
    pid_t ch_pid = fork();

    if (ch_pid == 0) {
        // Tell parent to trace this process
        ptrace(static_cast<__ptrace_request>(PTRACE_TRACEME), getpid(), nullptr, nullptr);
        raise(SIGSTOP); // stop myself so the parent can start tracing
        execvp(argv[programStart], &argv[programStart]);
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
        bool pageFaultOccurred = false;

        while(true) {
            pid_t who = wait(nullptr);
            if (errno)
                perror("After parent wait in loop");
            if (who == -1 || errno) break;
            
            struct user_regs_struct regs;

            ptrace((__ptrace_request) PTRACE_GETREGS, ch_pid, sizeof(regs), &regs);
            if (errno)
                perror("After GETREGS");

            memRefs++;

            
            uint64_t address = regs.rip;
            uint64_t pageNumber = address / pageSize; 

            if (policy == "fifo") {
                if (fifo(frames, pageNumber, pageAlloc)) {
                    pageFaultOccurred = true;
                    pgFaults++;
                }
            } else if (policy == "lru") {
                if (lru(frames, pageNumber, pageAlloc)) {
                    pageFaultOccurred = true;
                    pgFaults++;
                }
            } else if (policy == "clock") {
                if (clockPolicy(frames, pageNumber, pageAlloc, clockHand)) {
                    pageFaultOccurred = true;
                    pgFaults++;
                }
            } else if (policy == "lfu") {
                if (lfu(frames, pageNumber, pageAlloc)) {
                    pageFaultOccurred = true;
                    pgFaults++;
                }
            } else {
                    std::cerr << "Unknown policy: " << policy << std::endl;
                    return 1;
            }

            if (!quiet) {
                if (pageFaultOccurred) {
                    std::cout << "[" << memRefs << "/" << pgFaults << "] At: " << std::hex << regs.rip << std::dec << "   Page: " << pageNumber << std::endl;
                } else if (!pageFaultOccurred && verbose) {
                    std::cout << "[" << memRefs << "/" << pgFaults << "] At: " << std::hex << regs.rip << std::dec << "   Page: " << pageNumber << std::endl;
                }
                
                pageFaultOccurred = false;
            }
            

            // Continue tracing to the next system call of the child process
            ptrace((__ptrace_request) PTRACE_SINGLESTEP, ch_pid, nullptr, nullptr);
        }

        std::cout << "Memory References: " << memRefs << std::endl;
        std::cout << "Page Faults: " << pgFaults << std::endl;

        std::cout << "From Parent" << std::endl;
    }
    return 0;
}

