#include <rclcpp/rclcpp.hpp>
#include <thread>
#include <pthread.h>
#include <iostream>
#include <rclcpp_components/component_manager.hpp>
#include <class_loader/class_loader.hpp>

void pin_thread(std::thread &t, const std::vector<int>& cpu_ids) {
    cpu_set_t cpuset;
    CPU_ZERO(&cpuset);
    for (int cpu_id : cpu_ids) {
        CPU_SET(cpu_id, &cpuset);
    }

    int rc = pthread_setaffinity_np(t.native_handle(), sizeof(cpu_set_t), &cpuset);
    if (rc != 0) {
        std::cerr << "Error calling pthread_setaffinity_np: " << rc << "\n";
    }
}

void pin_thread(std::thread &t, int cpu_id) {
    pin_thread(t, std::vector<int>{cpu_id});
}

void pin_process(int cpu_id) {
    cpu_set_t cpuset;
    CPU_ZERO(&cpuset);
    CPU_SET(cpu_id, &cpuset);

    int rc = sched_setaffinity(0, sizeof(cpu_set_t), &cpuset);
    if (rc != 0) {
        std::cerr << "Error calling sched_setaffinity: " << rc << "\n";
    }
}

rclcpp_components::NodeInstanceWrapper create_node_instance(const std::string& library_name, const std::string& class_name) {
    class_loader::ClassLoader loader(library_name);
    auto factory = loader.createInstance<rclcpp_components::NodeFactory>(class_name);
    return factory->create_node_instance(rclcpp::NodeOptions().use_intra_process_comms(true));
}

int main(int argc, char ** argv) {
  pin_process(1); // Pin the entire process to CPU 1

  rclcpp::init(argc, argv);
  
  try {
    auto cant = create_node_instance("libcant.so", "rclcpp_components::NodeFactoryTemplate<CantNode>");
    auto pain_gss = create_node_instance("libpain_gss_component.so", "rclcpp_components::NodeFactoryTemplate<PainGss>");
    auto pain_imu = create_node_instance("libpain_imu_component.so", "rclcpp_components::NodeFactoryTemplate<PainImu>");
    auto pain_steeringangle = create_node_instance("libpain_steeringangle_component.so", "rclcpp_components::NodeFactoryTemplate<PainSteeringAngle>");
    auto pain_wheelspeeds = create_node_instance("libpain_wheelspeeds_component.so", "rclcpp_components::NodeFactoryTemplate<PainWheelspeeds>");
    auto state_guessr = create_node_instance("libstate_guessr_component.so", "rclcpp_components::NodeFactoryTemplate<StateGuessr>");
    auto driver_pedals = create_node_instance("libsloth_driver_pedals_component.so", "rclcpp_components::NodeFactoryTemplate<SlothDriver::Pedals>");
    auto rosbag_recorder = create_node_instance("librosbag2_transport.so", "rclcpp_components::NodeFactoryTemplate<rosbag2_transport::Recorder>");

    rclcpp::executors::MultiThreadedExecutor executor_1;
    executor_1.add_node(cant.get_node_base_interface(), true);
    std::thread spin_thread_1([&executor_1]() { sleep(1); executor_1.spin(); });
    
    rclcpp::executors::MultiThreadedExecutor executor_2;
    executor_2.add_node(pain_gss.get_node_base_interface(), true);
    executor_2.add_node(pain_imu.get_node_base_interface(), true);
    executor_2.add_node(pain_steeringangle.get_node_base_interface(), true);
    executor_2.add_node(pain_wheelspeeds.get_node_base_interface(), true);
    std::thread spin_thread_2([&executor_2]() { sleep(1); executor_2.spin(); });

    rclcpp::executors::MultiThreadedExecutor executor_3;
    executor_3.add_node(state_guessr.get_node_base_interface(), true);
    executor_3.add_node(driver_pedals.get_node_base_interface(), true);
    std::thread spin_thread_3([&executor_3]() { sleep(1); executor_3.spin(); });

    rclcpp::executors::MultiThreadedExecutor executor_4;
    executor_4.add_node(rosbag_recorder.get_node_base_interface(), true);
    std::thread spin_thread_4([&executor_4]() { sleep(1); executor_4.spin(); });

    pin_thread(spin_thread_1, 1); // Pin the spin thread to CPU 1
    pin_thread(spin_thread_2, 2); // Pin the spin thread to CPU 2
    pin_thread(spin_thread_3, 3); // Pin the spin thread to CPU 3
    pin_thread(spin_thread_4, {4, 5}); // Pin the spin thread to CPU 4 and 5
    
    spin_thread_1.join();
    spin_thread_2.join();
    spin_thread_3.join();
    spin_thread_4.join();
  } catch (const std::exception& e) {
    std::cerr << "Error creating nodes: " << e.what() << "\n";
  }

  rclcpp::shutdown();
  return 0;
}
