# coreography monitor

A [Foxglove](https://foxglove.dev) panel that shows how [coreography](../README.md)'s executors and
nodes load each CPU core. It draws one bar per core, split by executor, node and everything else.
It works with live data and with recorded bags.

![The coreography monitor panel in Foxglove: one bar per CPU core, split into colored segments per executor and node](docs/foxglove_plugin.png)

## What it reads

| topic | from | content |
| --- | --- | --- |
| `/diagnostics/coreography*` | every running coreography | one status per thread (core, allowed cores, CPU, owner) and one per executor (cores, CPU) |
| `/diagnostic/system` (optional) | a system monitor | the total load of each core |

You can change both topics in the panel settings. Every `DiagnosticArray` topic that starts with
the prefix is treated as a container, so a new container shows up without configuration.

The system topic is optional. Without it, the bars show only the container's own load. With it, they also
show what everything else (other processes, interrupts) uses on each core. The panel looks for a
`diagnostic_msgs/DiagnosticArray` with a status named `CPU Usage` that has one value per core,
with the keys `cpu0`, `cpu1`, ... in % of that core. Other values in that status are ignored.

All numbers are in % of one core, like in `top`.

## What you see

Each bar is one core. Every name gets its own color, so a thread that moves to another core
keeps its color.

- **executor name:** the executor's own threads, i.e. the callbacks of its nodes
- **node name:** threads the node started itself (driver I/O threads, ...)
- **container's name:** its threads outside executors (DDS, main thread, ...)
- **light grey:** everything else on that core (needs the system topic)

Hover over a bar to see the exact numbers. Click the percentage under a bar to open a Plot panel
next to this one (or to add to an existing one, like the Diagnostics panel does). The plot shows
that core's total load and the load of every executor pinned to that core.

A thread is counted on the core it last ran on. For threads pinned to one core (e.g. on isolated
cores) that's exact, for the others it's a snapshot. Node threads and the per-executor plot need
a coreography version that reports executor and node ownership. With an older version, node threads are
counted under the container itself and the plot shows only the core's total.

## Build and install

You need Node.js 18 or newer.

```bash
cd coreography_monitor
npm ci
npm test               # parsing and aggregation tests against a recorded coreography message
npm run local-install  # build and install into the Foxglove desktop app
npm run package        # or build a .foxe file, then install it via Settings -> Extensions
```

Then add the `coreography` panel to a layout.

The `COLCON_IGNORE` file stops colcon from searching `node_modules` when you build the
workspace.
