#pragma once

#include <string>
#include <thread>
#include <vector>

std::vector<int> to_int_vector(const std::vector<int64_t>& values);

void pin_thread(std::thread& t, const std::vector<int>& cpu_ids);
void pin_thread(std::thread& t, int cpu_id);

void pin_process(std::vector<int> cpu_ids);
void pin_process(int cpu_id);

// Sets the OS thread name (as seen e.g. in `ps -eLo tid,comm`). Names longer than 15
// characters are truncated, since that's the Linux/glibc limit for pthread_setname_np.
void set_thread_name(std::thread& t, const std::string& name);
