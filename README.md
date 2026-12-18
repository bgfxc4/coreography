# coreography

*core + choreography: coreography choreographs which of your ROS 2 nodes run together, and on
which CPU cores.*

A drop-in alternative to the `rclcpp_components` component container that lets you decide
**which nodes share an executor** and **which CPU cores each executor runs on**.

The standard component container puts every node into one executor, so you can't stop a slow
node from delaying a time-critical one, and you can't keep threads off cores you've reserved.
coreography loads the same component nodes, but you group them into named executors, give
each one its own thread and executor type, and pin it to specific cores. It can also pin the
middleware's threads.

Running many nodes in one process makes problems harder to find, so coreography also helps
with debugging:

- **Crashes:** when a callback throws, the log names the executor and its nodes. When a
  constructor throws, it names the node. Segfaults print a stack trace via `backward_ros`.
- **Startup checks:** if a library, a plugin or a config entry is wrong, the container says which
  one and exits, instead of running with half the nodes missing.
- **CPU load:** it reports the core and CPU usage of every thread and executor on `/diagnostics`,
  including threads the nodes started themselves. A [Foxglove panel](coreography_monitor/README.md)
  shows this per core, live or from a bag.

coreography was developed for the [DHBW Engineering](https://dhbw-engineering.de)'s Formula
Student driverless team. There it runs our autonomous race car's software stack on an NVIDIA Jetson Thor, where CPU load and timer jitter matter. It isn't tied to that use: it works with any
`rclcpp` component.

**Features**

- Any node registered with `RCLCPP_COMPONENTS_REGISTER_NODE` can be loaded, with no code changes.
- One thread per executor, each with its own `singlethreaded`, `multithreaded` or `events` executor.
- Pin executors, the threads nodes start themselves, the rest of the process and the Fast DDS
  threads to CPU cores.
- Intra-process communication can be turned on per node.
- Per-thread and per-executor CPU usage on `/diagnostics/coreography`, plus a
  [Foxglove panel](coreography_monitor/README.md) that shows it per core.
- If something is missing or broken, coreography fails at startup instead of running with half the
  nodes. Crash messages name the executor or node.

**Requirements**

- Linux. coreography uses `sched_setaffinity` and `/proc`.
- ROS 2 Jazzy or newer (for the `EventsExecutor`).
- `rclcpp`, `rclcpp_components`, `class_loader`, `diagnostic_msgs`, `backward_ros`.
- Pinning DDS threads by kind (`dds_cpu_ids`) only works with Fast DDS (`rmw_fastrtps_cpp`).
  Everything else works with any RMW.

## Contents

- [Quick start](#quick-start)
- [Configuration](#configuration)
- [Choosing an executor and intra-process comms](#choosing-an-executor-and-intra-process-comms)
- [Where threads end up](#where-threads-end-up)
- [Keeping the cores free (isolcpus)](#keeping-the-cores-free-isolcpus)
- [DDS threads](#dds-threads)
- [When a node crashes](#when-a-node-crashes)
- [Monitoring](#monitoring)
- [Limitations](#limitations)

## Quick start

Build it like any other package:

```bash
cd ~/ros2_ws/src
git clone <repository-url> coreography
cd ~/ros2_ws
rosdep install --from-paths src --ignore-src -y
colcon build --packages-select coreography
source install/setup.bash
```

The executable is `coreography`. [`config/example.yaml`](config/example.yaml) loads the
demo components from the `composition` package (`sudo apt install ros-$ROS_DISTRO-composition`):

- `talker` and `listener` each run in their own executor on their own core, with intra-process
  comms between them
- a service `server` and `client` share a third executor and core
- everything else runs on core 0

It needs at least 4 cores. Run it:

```bash
ros2 run coreography coreography --ros-args --params-file $(ros2 pkg prefix coreography)/share/coreography/config/example.yaml
```

Or from a launch file:

```python
from launch import LaunchDescription
from launch_ros.actions import Node

def generate_launch_description():
    return LaunchDescription([
        Node(
            package='coreography',
            executable='coreography',
            # no name= or namespace= here, see "Configuration"
            parameters=['my_config.yaml', 'talker_params.yaml'],
            output='screen',
        ),
    ])
```

Check where everything ended up:

```bash
top -H -p $(pidof coreography)   # executor threads show up as "talker", "listener", "services"
```

## Configuration

coreography reads everything from the ROS parameters of the node `coreography`. You can
pass several params files, and they're merged.

```yaml
coreography:
  ros__parameters:
    process_cpu_ids: [2]             # optional: cores for everything that isn't an executor
    use_intra_process_comms: false   # optional, default false: default for every node

    executors:
      can:                           # executor name, also its thread name (top -H, ps -L)
        cpu_ids: [3]                 # optional
        executor_type: "events"      # optional: "singlethreaded" (default), "multithreaded" or "events"
        nodes:
          can_driver:                # any key, only used to group the entries below
            library: "libcan_driver.so"
            plugin: "rclcpp_components::NodeFactoryTemplate<CanDriverNode>"
            name: "can_driver"       # optional, but recommended
            namespace: "/can"        # optional, must start with /
      lidar:
        cpu_ids: [4]
        executor_type: "events"
        nodes:
          lidar_driver:
            library: "liblidar_driver_component.so"
            plugin: "rclcpp_components::NodeFactoryTemplate<LidarDriverNode>"
            name: "lidar_driver"
            use_intra_process_comms: true   # optional, overrides the container's default

    dds_cpu_ids:                     # optional, Fast DDS only, see "DDS threads"
      shm: [3]
```

| parameter | type | default | meaning |
| --- | --- | --- | --- |
| `process_cpu_ids` | int[] | not pinned | cores for all threads that don't belong to an executor |
| `use_intra_process_comms` | bool | `false` | default for every node |
| `executors.<e>.cpu_ids` | int[] | `process_cpu_ids` | cores for this executor and the threads its nodes start |
| `executors.<e>.executor_type` | string | `singlethreaded` | `singlethreaded`, `multithreaded` or `events` |
| `executors.<e>.nodes.<n>.library` | string | required | shared library containing the component |
| `executors.<e>.nodes.<n>.plugin` | string | required | `rclcpp_components::NodeFactoryTemplate<ClassName>` |
| `executors.<e>.nodes.<n>.name` | string | class default | node name |
| `executors.<e>.nodes.<n>.namespace` | string | none | node namespace, starting with `/` |
| `executors.<e>.nodes.<n>.use_intra_process_comms` | bool | container default | per-node override |
| `dds_cpu_ids.{shm,udp,events,async}` | int[] | `process_cpu_ids` | cores for Fast DDS threads by kind |

Notes:

- **Finding `library` and `plugin`.** Each package that registers components lists them in
  `install/<package>/share/ament_index/resource_index/rclcpp_components/<package>`, one
  `ClassName;lib/libfoo.so` per line. You can also run `ros2 component types`. Wrap the class name
  in `rclcpp_components::NodeFactoryTemplate<...>` to get `plugin`. `library` is the bare file name.
  It's found through `LD_LIBRARY_PATH`, so source the workspace first.
- **Always set `name`, and don't set `name`/`namespace` on the container itself.** All nodes in the container see
  the process's global ROS arguments. If the launch file gives the container a `name=` or
  `namespace=`, every loaded node gets renamed too.
- **Node parameters don't go in here.** Put them in a normal params file under the node's name
  (like `talker_params.yaml` in the launch example) and pass it to coreography as well.
- **Order.** Executors are created, and nodes constructed, in alphabetical order of their keys.
- **Fail fast.** If a library or plugin can't be loaded, a node's constructor throws, or an
  entry under `executors`/`dds_cpu_ids` is unknown or has the wrong type, coreography logs the reason and exits before any executor
  starts.

## Choosing an executor and intra-process comms

### Executor type

- **`events`** is rclcpp's `EventsExecutor`, still under `rclcpp::experimental` in Jazzy. The
  middleware pushes an event for each message or timer. The other executors rebuild and poll a
  wait set on every iteration. Polling costs much more CPU and causes much more timer jitter.
  The `EventsExecutor` also starts a thread for its timers, which runs on the executor's
  `cpu_ids`. This is the best choice for most executors.
- **`singlethreaded`** is the classic `SingleThreadedExecutor`. It's the default, because it's
  the most widely tested.
- **`multithreaded`** is a `MultiThreadedExecutor` with rclcpp's default thread count (one per
  hardware thread). All of its threads share the executor's `cpu_ids`. Use it with callback
  groups when the nodes in one executor need to run callbacks in parallel.

### Intra-process communication

The container's `use_intra_process_comms` is the default for every node, and a node's own
setting overrides it. A message only goes intra-process if both the publishing and the
subscribing node have it turned on. Otherwise it goes over DDS, the same as between two processes.
So you can mix nodes with it on and off.

- When it's on, publishing to a topic that also has a subscriber outside the intra-process group
  (another process, a node in the container with it turned off, or `ros2 bag record`) sends every message
  both intra-process and over DDS. On high-rate topics that are also recorded, this usually costs
  more than it saves.
- It pays off for large messages (point clouds, images) passed between a few nodes and not
  recorded. Publish them as a `std::unique_ptr`. If a topic has a single intra-process
  subscriber, that subscriber gets the message without a copy.
- It applies to the whole node: all of its publishers and subscriptions, and any nodes it creates
  from its own `NodeOptions`.

## Where threads end up

- Executor threads run on their executor's `cpu_ids`.
- Threads that a node starts in its constructor (driver I/O threads, web servers, ...) inherit
  their executor's `cpu_ids` too. coreography pins the main thread to those cores while it constructs
  the executor's nodes.
- An executor without `cpu_ids` runs on `process_cpu_ids`.
- Everything else runs on `process_cpu_ids`. This includes the middleware's threads, unless
  they're moved with `dds_cpu_ids`.

With `isolcpus` (see below), give each executor exactly one core. The scheduler doesn't balance
threads across isolated cores, so an executor on `[7, 8]` just stays on one of them.

## Keeping the cores free (isolcpus)

coreography only controls where its own threads run. To keep everything else (other processes, kernel
threads, interrupts) off those cores, isolate them with kernel parameters. For example, to
reserve cores 2-13 and send interrupts to cores 0-1:

```
isolcpus=domain,managed_irq,2-13 irqaffinity=0-1
```

- **GRUB** (most x86 machines): add the parameters to `GRUB_CMDLINE_LINUX_DEFAULT` in
  `/etc/default/grub`, run `sudo update-grub`, and reboot.
- **extlinux** (e.g. NVIDIA Jetson): add them to the end of the `APPEND` line of your boot entry
  in `/boot/extlinux/extlinux.conf`. Copy the original entry to a second label first, so you can
  still boot it from the boot menu if something goes wrong.

`nohz_full=` and `rcu_nocbs=` are often added as well. They only have an effect if the kernel is
built with `CONFIG_NO_HZ_FULL` and `CONFIG_RCU_NOCB_CPU`.

After rebooting, check:

```bash
cat /sys/devices/system/cpu/isolated   # 2-13
cat /proc/irq/default_smp_affinity     # 3, i.e. cores 0-1
```

Unpinned processes now share the non-isolated cores, so pin heavy processes that run next to
the container (SLAM, `ros2 bag record`, ...) with `taskset -c <cores>`.

## DDS threads

The middleware's threads run on `process_cpu_ids`. With Fast DDS, you can move them by kind
with `dds_cpu_ids`, matched by their thread name. Every entry is optional:

| entry | threads | what they do |
| --- | --- | --- |
| `shm` | `dds.shm.*` | receive data from other processes over shared memory |
| `udp` | `dds.udp.*` | receive over UDP, including discovery |
| `events` | `dds.ev.*` | heartbeats, acks and other timed events |
| `async` | `dds.asyn.*` | asynchronous sending |

coreography moves these threads once, at startup. Threads that Fast DDS creates later stay on
`process_cpu_ids`. To experiment on a running system, move a single thread by hand with
`taskset -p -c <cpu> <tid>`.

## When a node crashes

All nodes share one process, so a crash in one node takes all of them down. coreography tries to tell
you which node caused it:

- An exception in a callback is logged with the executor and its nodes:
  `Executor vehicle (nodes: state_estimator, controller) crashed: <message>`.
  To narrow it down, move the node you suspect into an executor of its own.
- An exception in a constructor is logged with the node:
  `Node can_driver (...) threw in its constructor: <message>`.
- A segfault or abort has no message. The [backward_ros](https://github.com/pal-robotics/backward_ros)
  stack trace printed after it shows the library and function. Frame `#0` is where it crashed.

coreography unsets `DEBUGINFOD_URLS` for its own process. Ubuntu sets this variable in every login
shell. When it's set, backward_ros tries to download debug symbols while printing the stack
trace, which hangs forever on a machine without network access.

## Monitoring

Once per second, coreography publishes a `diagnostic_msgs/DiagnosticArray` on
`/diagnostics/coreography` containing:

- one status per thread (`<thread name> (tid <tid>)`), with `pid`, `tid`, `cpu_core` (current
  core), `cpus_allowed` and `cpu_usage_percent`. Threads that belong to an executor also have
  `executor`. Threads started by a node also have `node`.
- one status per executor (`executor <name>`), with `cpu_ids` and `cpu_usage_percent`. An
  executor's usage includes the threads its nodes started.

The easiest way to read it is the **coreography monitor** in
[`coreography_monitor/`](coreography_monitor/README.md), a Foxglove panel with one bar per
core, split by executor and node. It works live and with bags.

![The coreography monitor panel in Foxglove: one bar per CPU core, split into colored segments per executor and node](coreography_monitor/docs/foxglove_plugin.png)

You can also use `rqt_runtime_monitor`, Foxglove's built-in diagnostics panels, or
`ros2 topic echo /diagnostics/coreography`, or check from a shell:

```bash
pid=$(pidof coreography)
for t in /proc/$pid/task/*; do echo "$(cat $t/comm) $(grep Cpus_allowed_list $t/status)"; done
top -H -p $pid
```

## Limitations

- Linux only.
- Nodes can't be loaded or unloaded at runtime. coreography doesn't offer the `ros2 component load`
  services. The node set is fixed at startup.
- The `multithreaded` executor's thread count can't be configured yet.
- Thread names are truncated to 15 characters, so keep executor names short.
- The build adds `-mcpu=native` when the compiler supports it. The binary is tuned for the
  machine it was built on, so build on the target machine or remove that flag for
  cross-compiling.

## License

[WTFPL](LICENSE).
