#include "doom/thread_cpu_monitor.hpp"

#include <dirent.h>
#include <unistd.h>

#include <fstream>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <string>

#include <diagnostic_msgs/msg/diagnostic_status.hpp>
#include <diagnostic_msgs/msg/key_value.hpp>

diagnostic_msgs::msg::DiagnosticArray ThreadCpuMonitor::sample(pid_t pid) {
    diagnostic_msgs::msg::DiagnosticArray array;
    const long clk_tck = sysconf(_SC_CLK_TCK);
    const auto now = std::chrono::steady_clock::now();

    const std::string task_dir = "/proc/" + std::to_string(pid) + "/task";
    DIR* dir = opendir(task_dir.c_str());
    if (dir == nullptr) {
        return array;
    }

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

        diagnostic_msgs::msg::KeyValue pid_kv; pid_kv.key = "pid"; pid_kv.value = std::to_string(pid);
        diagnostic_msgs::msg::KeyValue tid_kv; tid_kv.key = "tid"; tid_kv.value = tid_str;
        diagnostic_msgs::msg::KeyValue core_kv; core_kv.key = "cpu_core"; core_kv.value = std::to_string(processor);
        diagnostic_msgs::msg::KeyValue allowed_kv; allowed_kv.key = "cpus_allowed"; allowed_kv.value = cpus_allowed;
        diagnostic_msgs::msg::KeyValue percent_kv; percent_kv.key = "cpu_usage_percent"; percent_kv.value = percent_str.str();
        status.values = {pid_kv, tid_kv, core_kv, allowed_kv, percent_kv};

        array.status.push_back(std::move(status));
    }
    closedir(dir);

    return array;
}
