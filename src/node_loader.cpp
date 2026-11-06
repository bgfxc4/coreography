#include "doom/node_loader.hpp"

#include <map>
#include <memory>

#include <rclcpp/rclcpp.hpp>
#include <class_loader/class_loader.hpp>

rclcpp_components::NodeInstanceWrapper create_node_instance(
    const std::string& library_name,
    const std::string& class_name,
    const std::optional<std::string>& node_name,
    const std::optional<std::string>& node_namespace,
    bool use_intra_process_comms) {

    // map is deliberately leaked, so it is not destroyed. One loader per lib
    static auto* loaders = new std::map<std::string, std::unique_ptr<class_loader::ClassLoader>>();
    auto& loader = (*loaders)[library_name];
    if (!loader) {
        try {
            loader = std::make_unique<class_loader::ClassLoader>(library_name);
        } catch (const std::exception& e) {
            loaders->erase(library_name);
            RCLCPP_ERROR(rclcpp::get_logger("sloth_core_container"), "Failed to load library '%s': %s", library_name.c_str(), e.what());
            throw;
        }
    }

    std::shared_ptr<rclcpp_components::NodeFactory> factory;
    try {
        factory = loader->createInstance<rclcpp_components::NodeFactory>(class_name);
    } catch (const std::exception& e) {
        RCLCPP_ERROR(rclcpp::get_logger("sloth_core_container"), "Failed to create instance of class '%s' from library '%s': %s", class_name.c_str(), library_name.c_str(), e.what());
        throw;
    }

    rclcpp::NodeOptions options;
    options.use_intra_process_comms(use_intra_process_comms);

    // remap the node name/namespace the same way rclcpp_components::ComponentManager does
    std::vector<std::string> remap_args;
    if (node_name.has_value()) {
        remap_args.insert(remap_args.end(), {"--ros-args", "-r", "__node:=" + node_name.value()});
    }
    if (node_namespace.has_value()) {
        remap_args.insert(remap_args.end(), {"--ros-args", "-r", "__ns:=" + node_namespace.value()});
    }
    if (!remap_args.empty()) {
        options.arguments(remap_args);
    }

    try {
        return factory->create_node_instance(options);
    } catch (const std::exception& e) {
        RCLCPP_FATAL(rclcpp::get_logger("sloth_core_container"), "Node %s (%s) threw in its constructor: %s",
                     node_name.value_or("<default name>").c_str(), class_name.c_str(), e.what());
        throw;
    }
}
