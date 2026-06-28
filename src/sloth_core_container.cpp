#include <rclcpp/rclcpp.hpp>
#include <thread>
#include <pthread.h>
#include <iostream>
#include <rclcpp_components/component_manager.hpp>
#include <class_loader/class_loader.hpp>



enum class ExecutorType {
    Singlethreaded,
    Multithreaded,
};

struct ExecutorConfig {
    std::vector<std::tuple<std::string, std::string>> node_names;
    std::optional<std::vector<int>> cpu_ids;
    ExecutorType executor_type = ExecutorType::Singlethreaded;
};

struct ContainerConfig {
    std::optional<std::vector<int>> process_cpu_ids;
    std::vector<ExecutorConfig> executors;
} config = {
    .process_cpu_ids = std::vector<int>{1},
    .executors = {
        {
            .node_names = {
                {"libcant.so", "rclcpp_components::NodeFactoryTemplate<CantNode>"},
            },
            .cpu_ids = std::vector<int>{1, 2},
            .executor_type = ExecutorType::Multithreaded,
        },
        {
            .node_names = {
                {"libpain_gss_component.so", "rclcpp_components::NodeFactoryTemplate<PainGss>"},
                {"libpain_imu_component.so", "rclcpp_components::NodeFactoryTemplate<PainImu>"},
                {"libpain_steeringangle_component.so", "rclcpp_components::NodeFactoryTemplate<PainSteeringAngle>"},
                {"libpain_wheelspeeds_component.so", "rclcpp_components::NodeFactoryTemplate<PainWheelspeeds>"},
                {"libpain_gps_component.so", "rclcpp_components::NodeFactoryTemplate<PainGps>"},
                {"libstate_guessr_component.so", "rclcpp_components::NodeFactoryTemplate<StateGuessr>"},
                {"libsloth_driver_pedals_component.so", "rclcpp_components::NodeFactoryTemplate<SlothDriver::Pedals>"},
            },
            .cpu_ids = std::vector<int>{3}
        },
        {
            .node_names = {
                {"libsloth_inverters_component.so", "rclcpp_components::NodeFactoryTemplate<SlothInverters>"},
                {"libsloth_sysel_state_machine_component.so", "rclcpp_components::NodeFactoryTemplate<SlothSysel::StateMachine>"},
                {"libsloth_sysel_as_state_machine_component.so", "rclcpp_components::NodeFactoryTemplate<SlothSysel::AsStateMachine>"},
            },
            .cpu_ids = std::vector<int>{4}
        },
        {
            .node_names = {
                {"liburinay_component.so", "rclcpp_components::NodeFactoryTemplate<UrinayNode>"},
                {"libtrajectory_calculator_component.so", "rclcpp_components::NodeFactoryTemplate<trajectory_calculator::TrajectoryCalculator>"},
                {"liboptimization_component.so", "rclcpp_components::NodeFactoryTemplate<RacelineOptimization>"},
            },
            .cpu_ids = std::vector<int>{5}
        },
        {
            .node_names = {
                {"libmapping_node.so", "rclcpp_components::NodeFactoryTemplate<MappingNode>"},
                // {"libbasic_motion_controller_component.so", "rclcpp_components::NodeFactoryTemplate<BasicMotionController>"},
                {"libcontroller_framework_lib.so", "rclcpp_components::NodeFactoryTemplate<motion_controller>"},
                
                {"libcubemars_bridge_component.so", "rclcpp_components::NodeFactoryTemplate<MotionToCanNode>"},
            },
            .cpu_ids = std::vector<int>{6}
        },
        {
            .node_names = {
                {"liblidar_perception_cuda_component.so", "rclcpp_components::NodeFactoryTemplate<perception_cuda::LidarPerceptionNode>"},
                {"libTC_TV.so", "rclcpp_components::NodeFactoryTemplate<tc_tv::TC_TV>"},
            },
            .cpu_ids = std::vector<int>{7}
        },
        {
            .node_names = {
                {"libhesai_ros_driver_component.so", "rclcpp_components::NodeFactoryTemplate<HesaiDriverNode>"},
            },
        },
    }
};

void pin_thread(std::thread &t, const std::vector<int>& cpu_ids) {
    cpu_set_t cpuset;
    CPU_ZERO(&cpuset);
    for (int cpu_id : cpu_ids) {
        CPU_SET(cpu_id, &cpuset);
    }

    int rc = pthread_setaffinity_np(t.native_handle(), sizeof(cpu_set_t), &cpuset);
    if (rc != 0) {
        RCLCPP_ERROR(rclcpp::get_logger("sloth_core_container"), "Error calling pthread_setaffinity_np: %d", rc);
    }
}

void pin_thread(std::thread &t, int cpu_id) {
    pin_thread(t, std::vector<int>{cpu_id});
}

void pin_process(std::vector<int> cpu_ids) {
    cpu_set_t cpuset;
    CPU_ZERO(&cpuset);
    for (int cpu_id : cpu_ids) {
        CPU_SET(cpu_id, &cpuset);
    }

    int rc = sched_setaffinity(0, sizeof(cpu_set_t), &cpuset);
    if (rc != 0) {
        RCLCPP_ERROR(rclcpp::get_logger("sloth_core_container"), "Error calling sched_setaffinity: %d", rc);
    }
}

void pin_process(int cpu_id) {
    pin_process(std::vector<int>{cpu_id});
}

rclcpp_components::NodeInstanceWrapper create_node_instance(const std::string& library_name, const std::string& class_name) {
    class_loader::ClassLoader loader(library_name);
    auto factory = loader.createInstance<rclcpp_components::NodeFactory>(class_name);
    return factory->create_node_instance(rclcpp::NodeOptions().use_intra_process_comms(true));
}

int main(int argc, char ** argv) {
    if (config.process_cpu_ids.has_value()) {
        pin_process(config.process_cpu_ids.value());
    }

    rclcpp::init(argc, argv);
    
    std::vector<std::thread> executor_threads;
    std::vector<rclcpp_components::NodeInstanceWrapper> node_instances; // keep node instances alive

    for (const auto& executor_config : config.executors) {
        rclcpp::Executor* executor;
        if (executor_config.executor_type == ExecutorType::Multithreaded) {
            executor = new rclcpp::executors::MultiThreadedExecutor(rclcpp::ExecutorOptions());
        } else {
            executor = new rclcpp::executors::SingleThreadedExecutor(rclcpp::ExecutorOptions());
        }

        for (const auto& [library_name, class_name] : executor_config.node_names) {
            node_instances.push_back(create_node_instance(library_name, class_name));
            executor->add_node(node_instances.back().get_node_base_interface(), true);
            RCLCPP_INFO(rclcpp::get_logger("sloth_core_container"), "Added node %s from library %s to executor", class_name.c_str(), library_name.c_str());
        }

        std::thread& t = executor_threads.emplace_back([executor]() { sleep(1); executor->spin(); });

        if (executor_config.cpu_ids.has_value()) {
            pin_thread(t, executor_config.cpu_ids.value());
        }
    }

    // wait for all executor threads to finish
    for (auto& t : executor_threads) {
        t.join();
    }

    rclcpp::shutdown();
    return 0;
}
