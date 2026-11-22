# doom

A small replacement for the rclcpp_components container. It can load component nodes into
one process like the usual container does, but has control over which nodes share an 
executor and can pin certain executors / nodes to specific cpu cores

The executable is `sloth_core_container`. It's normally started by the `startup` package,
whose launch files list the nodes in Python, similar to `LoadComposableNodes`:

```python
LoadDoomExecutors([
    Executor('planning', cpu_ids=[9], nodes=[
        DoomNode(package='urinay', plugin='UrinayNode', name='urinay'),
    ]),
])
```

`startup/doom.py` turns that into the config below. See the `startup` README.

## Config

If you start doom yourself, everything is read from ROS parameters of the node
`sloth_core_container`:

```yaml
sloth_core_container:
  ros__parameters:
    process_cpu_ids: [2]          # everything that isn't an executor (DDS threads, ...)
    use_intra_process_comms: false   # optional, default for every node (default false), see "Executors and intra-process"

    executors:
      can:                        # also the thread name, so it shows up in top -H
        cpu_ids: [3]
        executor_type: "events"   # "singlethreaded" (default), "multithreaded" or "events"
        nodes:
          cant:
            library: "libcant.so"
            plugin: "rclcpp_components::NodeFactoryTemplate<CantNode>"
            name: "cant"
            namespace: "/can"     # optional, has to start with a /
      lidar:
        cpu_ids: [4]
        executor_type: "events"
        nodes:
          hesai_ros_driver:
            library: "libhesai_ros_driver_component.so"
            plugin: "rclcpp_components::NodeFactoryTemplate<HesaiDriverNode>"
            name: "hesai_ros_driver"
            use_intra_process_comms: true   # optional, overrides the one above for this node

    dds_cpu_ids:                  # optional, see below
      shm: [3]
```

- `library` and the class inside `plugin` are listed in
  `install/<package>/share/ament_index/resource_index/rclcpp_components/<package>`.
- `plugin` needs the `rclcpp_components::NodeFactoryTemplate<...>` around the class name.
- Always set `name`. doom's nodes see the process' global ROS arguments, so start doom
  without `name=`/`namespace=` in the launch file, otherwise every node gets renamed.
- You can pass several params files, they get merged.
- There are no per-node parameters in here. Put them into a params file under the node's
  name like for any other node.

If a library or plugin can't be loaded, or a node's constructor throws, doom logs why and
exits, so you don't drive with half the stack missing.

## Executors and intra-process

`executor_type: "events"` is rclcpp's `EventsExecutor` (experimental in Jazzy). The middleware
pushes an event per message/timer instead of the executor rebuilding and polling a wait set every
time, so it costs a fraction of the CPU of the `SingleThreadedExecutor` and has far less timer jitter.
It starts one extra thread for its timers in `spin()`, which inherits the executor's `cpu_ids`.

The container's `use_intra_process_comms` (default false) is the default for every node, a
node's own `use_intra_process_comms` overrides it. The startup configs set it on every node and
leave the container's out, so each node's setting is visible next to it. A message only goes intra-process if the publishing and
the subscribing node both have it on, otherwise it goes over DDS like between two processes,
so mixing is fine. Things to know:

- With it on, every publish to a topic that also has a subscriber outside doom, or in a node of
  doom with it off, goes both intra-process and over DDS. The recorder subscribes generically and
  never takes part, so every recorded topic has such a subscriber. For the high-rate control
  topics that costs more than it saves: leave it off there, with the events executor.
- It pays off for large messages between a few nodes that aren't recorded, e.g. the
  pointcloud from the lidar driver to perception. Publish them as a `std::unique_ptr`, then a
  single intra-process subscriber gets the message without a copy.
- It applies to the whole node: all of its publishers and subscriptions, and nodes it creates
  itself from its `NodeOptions` (e.g. graphslam's frontend).

Benchmark on the car (2026-11-03, Fast DDS, the ev_doom layout with synthetic nodes at the rates of
a real ev bag, ~11k msg/s inside doom, recorder in doom; 3 runs of 45 s each):

| | doom CPU cores | latency p50/p99 | struggle 1 kHz timer jitter p99 | lost in the chain |
| --- | --- | --- | --- | --- |
| singlethreaded + IPC on | 2.11-2.28 | 96-110/650-720 µs | 170-180 µs | 3-6 |
| events + IPC off | 0.74-0.77 | 20-24/69-226 µs | 1-5 µs | 0, once 9 (one 2 ms stall) |

## Where threads end up

- executor threads run on their executor's `cpu_ids`
- threads a node starts in its constructor (cant's CAN threads, novatel, foxglove, ...) inherit
  their executor's `cpu_ids` too
- everything else, e.g. the DDS threads, runs on `process_cpu_ids`

With `isolcpus`, give every executor exactly one core. The scheduler doesn't move threads
between isolated cores, so an executor on `[7, 8]` just ends up sitting on one of them.

## Keeping the cores free

doom only decides where its own threads go. To keep everything else (other processes, the
kernel, interrupts) off the cores, isolate them with kernel parameters. Append this to the kernel command line:

```
isolcpus=domain,managed_irq,2-13 irqaffinity=0-1
```

The Jetson boots via extlinux, not GRUB. Add it to the end of the `APPEND` line of
`LABEL primary` in `/boot/extlinux/extlinux.conf`. Copy the original entry to a second label
first, so you can still pick it in the boot menu if something goes wrong.

`nohz_full` and `rcu_nocbs` are usually part of this, but our kernel is built without
`CONFIG_NO_HZ_FULL` and `CONFIG_RCU_NOCB_CPU`, so it ignores them.

After a reboot:

```bash
cat /sys/devices/system/cpu/isolated   # 2-13
cat /proc/irq/default_smp_affinity     # 3, i.e. cores 0-1
```

Anything that isn't pinned now runs on cores 0-1, so pin heavy processes that run next to
doom (graphslam, `ros2 bag record`, ...) with `taskset -c <cores>`.

## DDS threads

The middleware's (Fast DDS) threads run on `process_cpu_ids`. If they get too busy, move them
by kind with `dds_cpu_ids`, every entry is optional:

| entry | threads | what they do |
| --- | --- | --- |
| `shm` | `dds.shm.*` | receive data from other processes over shared memory |
| `udp` | `dds.udp.*` | receive over UDP, including discovery |
| `events` | `dds.ev.*` | heartbeats, acks and other timed events |
| `async` | `dds.asyn.*` | asynchronous sending |

doom moves them once at startup. To try something out while it's running, move a single
thread by hand: `taskset -p -c <cpu> <tid>`.

## When a node crashes

All nodes share one process, so one crashing node still takes all of them down. To find the
one that did:

- an exception in a callback is logged with its executor and that executor's nodes:
  `Executor vehicle (nodes: state_guessr, sloth_driver, ...) crashed: <message>`.
  Put a node you suspect into an executor of its own to know for sure.
- an exception in a constructor is logged with the node:
  `Node cant (...) threw in its constructor: <message>`
- a segfault or abort has no message, the backward_ros stack trace printed after it shows the
  library and function (`#0` is where it crashed).

doom unsets `DEBUGINFOD_URLS` for itself. Ubuntu sets it in every login shell, and with it
backward_ros tries to download debug symbols when printing the stack trace, which hangs
forever without network.

## Checking it

doom publishes one entry per thread on `/diagnostics/sloth_core_container` (current core,
allowed cores, cpu usage), plus one entry per executor (`executor <name>`: its cores and cpu
usage). A thread that belongs to an executor also has `executor`, and `node` if a node started it
in its constructor (CAN threads, drivers, ...). An executor's cpu usage includes those node
threads.

The foxglove panel in `foxglove_doom_monitor/` (workspace root) shows this per core. Or from a
shell:

```bash
pid=$(pgrep -x sloth_core_cont)
for t in /proc/$pid/task/*; do echo "$(cat $t/comm) $(grep Cpus_allowed_list $t/status)"; done
top -H -p $pid
```
