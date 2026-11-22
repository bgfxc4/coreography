#pragma once

#include <string>
#include <thread>
#include <vector>

#include <sys/types.h>

std::vector<int> to_int_vector(const std::vector<int64_t>& values);

void pin_thread(std::thread& t, const std::vector<int>& cpu_ids);
void pin_thread(std::thread& t, int cpu_id);

// Pins a thread of this process by its tid (as listed in /proc/self/task). Returns false if
// that failed, e.g. because the thread has exited in the meantime.
bool pin_thread_id(pid_t tid, const std::vector<int>& cpu_ids);

// Pins every thread of this process whose name (as in /proc/self/task/<tid>/comm) starts with
// name_prefix.
void pin_threads_by_name(const std::string& name_prefix, const std::vector<int>& cpu_ids);

// Pins every thread that currently exists in this process (walks /proc/self/task)
// Threads started afterwards inherit the mask of whichever thread creates them.
void pin_process(std::vector<int> cpu_ids);
void pin_process(int cpu_id);

// Pins only the calling thread. Threads it creates from now on inherit this mask.
void pin_current_thread(const std::vector<int>& cpu_ids);

// The CPUs the calling thread is currently allowed to run on.
std::vector<int> current_thread_cpus();

// The tids of all threads that currently exist in this process (walks /proc/self/task)
std::vector<pid_t> list_thread_ids();

// Sets the OS thread name (as seen e.g. in `ps -eLo tid,comm`). Names longer than 15
// characters are truncated, since that's the Linux/glibc limit for pthread_setname_np.
void set_thread_name(std::thread& t, const std::string& name);
