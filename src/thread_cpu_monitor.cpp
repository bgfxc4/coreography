#include "coreography/thread_cpu_monitor.hpp"

#include <dirent.h>
#include <unistd.h>

#include <fstream>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <string>

#include <diagnostic_msgs/msg/diagnostic_status.hpp>
#include <diagnostic_msgs/msg/key_value.hpp>

namespace {

diagnostic_msgs::msg::KeyValue key_value(const std::string& key, const std::string& value) {
    diagnostic_msgs::msg::KeyValue kv;
    kv.key = key;
    kv.value = value;
    return kv;
}

} // namespace

void ThreadOwners::set(pid_t tid, ThreadOwner owner) {
    std::lock_guard<std::mutex> lock(mutex_);
    owners_[tid] = std::move(owner);
}

std::optional<ThreadOwner> ThreadOwners::get(pid_t tid) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = owners_.find(tid);
    if (it == owners_.end()) {
        return std::nullopt;
    }
    return it->second;
}

ThreadCpuMonitor::ThreadCpuMonitor(std::vector<ExecutorInfo> executors, std::shared_ptr<const ThreadOwners> owners)
    : executors_(std::move(executors)), owners_(std::move(owners)) {
    for (const auto& executor : executors_) {
        executor_by_thread_name_.emplace(executor.name.substr(0, 15), executor.name);
    }
}

diagnostic_msgs::msg::DiagnosticArray ThreadCpuMonitor::sample(pid_t pid) {
    diagnostic_msgs::msg::DiagnosticArray array;
    const long clk_tck = sysconf(_SC_CLK_TCK);
    const auto now = std::chrono::steady_clock::now();

    const std::string task_dir = "/proc/" + std::to_string(pid) + "/task";
    DIR* dir = opendir(task_dir.c_str());
    if (dir == nullptr) {
        return array;
    }

    // per executor: its own threads plus the threads its nodes started
    std::unordered_map<std::string, double> executor_cpu;

    struct dirent* entry;
    while ((entry = readdir(dir)) != nullptr) {
        const std::string tid_str = entry->d_name;
        if (tid_str == "." || tid_str == "..") {
            continue;
        }

        std::ifstream stat_file(task_dir + "/" + tid_str + "/stat");
        std::string line;
        if (!stat_file.is_open() || !std::getline(stat_file, line)) {
            continue;
        }

        // comm is whatever the thread named itself and may contain spaces/parens, so split
        // around the last ')' rather than tokenizing the whole line.
        const auto open_paren = line.find('(');
        const auto close_paren = line.rfind(')');
        if (open_paren == std::string::npos || close_paren == std::string::npos) {
            continue;
        }
        const std::string comm = line.substr(open_paren + 1, close_paren - open_paren - 1);

        std::istringstream rest(line.substr(close_paren + 1));
        std::vector<std::string> fields; // fields[0] is proc field 3 (state)
        std::string field;
        while (rest >> field) {
            fields.push_back(field);
        }
        if (fields.size() < 39 - 3 + 1) {
            continue;
        }
        const long long utime = std::stoll(fields[14 - 3]);
        const long long stime = std::stoll(fields[15 - 3]);
        const int processor = std::stoi(fields[39 - 3]);
        const long long ticks = utime + stime;

        double cpu_percent = 0.0;
        const int tid = std::stoi(tid_str);
        auto prev_it = previous_.find(tid);
        if (prev_it != previous_.end()) {
            const double elapsed_secs = std::chrono::duration<double>(now - prev_it->second.time).count();
            if (elapsed_secs > 0.0 && clk_tck > 0) {
                cpu_percent = static_cast<double>(ticks - prev_it->second.ticks) / (clk_tck * elapsed_secs) * 100.0;
            }
        }
        previous_[tid] = Sample{ticks, now};

        // the affinity mask, i.e. where the thread may run, as opposed to where it last ran
        std::string cpus_allowed = "?";
        std::ifstream status_file(task_dir + "/" + tid_str + "/status");
        for (std::string status_line; std::getline(status_file, status_line);) {
            if (status_line.rfind("Cpus_allowed_list:", 0) == 0) {
                std::istringstream(status_line.substr(std::strlen("Cpus_allowed_list:"))) >> cpus_allowed;
                break;
            }
        }

        diagnostic_msgs::msg::DiagnosticStatus status;
        status.name = comm + " (tid " + tid_str + ")";
        status.hardware_id = std::to_string(pid);
        status.level = diagnostic_msgs::msg::DiagnosticStatus::OK;

        std::ostringstream message;
        message << "running on cpu core " << processor << " (allowed: " << cpus_allowed << "), " << std::fixed << std::setprecision(1) << cpu_percent << "% cpu usage";
        status.message = message.str();

        std::ostringstream percent_str;
        percent_str << std::fixed << std::setprecision(1) << cpu_percent;

        status.values = {
            key_value("pid", std::to_string(pid)),
            key_value("tid", tid_str),
            key_value("cpu_core", std::to_string(processor)),
            key_value("cpus_allowed", cpus_allowed),
            key_value("cpu_usage_percent", percent_str.str()),
        };

        // what this thread's load belongs to, see the header. The dds.* threads are checked first,
        // Fast DDS may start some of them while a node is being constructed.
        ThreadOwner thread_owner;
        if (comm.rfind("dds.", 0) == 0) {
            // the middleware's
        } else if (auto known = owners_->get(tid)) {
            thread_owner = *known;
        } else if (auto it = executor_by_thread_name_.find(comm); it != executor_by_thread_name_.end()) {
            thread_owner.executor = it->second;
        }
        if (!thread_owner.executor.empty()) {
            executor_cpu[thread_owner.executor] += cpu_percent;
            status.values.push_back(key_value("executor", thread_owner.executor));
        }
        if (!thread_owner.node.empty()) {
            status.values.push_back(key_value("node", thread_owner.node));
        }

        array.status.push_back(std::move(status));
    }
    closedir(dir);

    for (const auto& executor : executors_) {
        diagnostic_msgs::msg::DiagnosticStatus status;
        status.name = "executor " + executor.name;
        status.hardware_id = std::to_string(pid);
        status.level = diagnostic_msgs::msg::DiagnosticStatus::OK;
        std::ostringstream percent_str;
        percent_str << std::fixed << std::setprecision(1) << executor_cpu[executor.name];
        status.message = "cpu " + executor.cpu_ids + ", " + percent_str.str() + "% cpu usage";
        status.values = {
            key_value("cpu_ids", executor.cpu_ids),
            key_value("cpu_usage_percent", percent_str.str()),
        };
        array.status.push_back(std::move(status));
    }

    return array;
}
