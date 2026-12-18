// Parses the two kinds of diagnostic_msgs/DiagnosticArray this panel reads:
//  - coreography's /diagnostics/<container>: one status per thread, plus one per executor named
//    "executor <name>" (see ../src/thread_cpu_monitor.cpp in the coreography package)
//  - a system monitor's topic (optional): a status named "CPU Usage" with keys cpu0, cpu1, ...
// All cpu values are in % of one core, like top.

export type KeyValue = { key: string; value: string };
export type DiagnosticStatusMsg = {
  name: string;
  message?: string;
  hardware_id?: string;
  values?: readonly KeyValue[];
};
export type DiagnosticArrayMsg = { status?: readonly DiagnosticStatusMsg[] };

// what a thread's load belongs to:
//  - executor: the executor's own threads, running the callbacks of its nodes
//  - node:     a thread a node started in its constructor
//  - dds:      the middleware's threads
//  - container: everything else (main, diagnostics, rclcpp internals)
export type ThreadOwner = "executor" | "node" | "dds" | "container";

export type ContainerThread = {
  name: string;
  core: number;
  cpu: number;
  owner: ThreadOwner;
  executor: string;
  node: string;
};

export type ContainerExecutor = {
  name: string;
  // e.g. "9", "9,10", or "process"
  cpuIds: string;
  // its own threads plus the threads its nodes started
  cpu: number;
};

export type ContainerSample = {
  topic: string;
  // the container's name, from its topic
  container: string;
  threads: ContainerThread[];
  executors: ContainerExecutor[];
  // false for a container from before the executor/node attribution: threads are then grouped by
  // their name, threads a node started show up as the container's own
  attributed: boolean;
};

export type SystemSample = {
  // index = core, % of that core
  cores: number[];
  // all cores, % of the whole machine
  total?: number;
};

function toMap(values: readonly KeyValue[] | undefined): Map<string, string> {
  return new Map((values ?? []).map((kv) => [kv.key, kv.value]));
}

function toNumber(value: string | undefined): number {
  const n = Number.parseFloat(value ?? "");
  return Number.isFinite(n) ? n : 0;
}

const THREAD_NAME = /^(.*) \(tid \d+\)$/;
const EXECUTOR_PREFIX = "executor ";

// the container's own threads are named after its executable, truncated to 15 characters, and lttng's
// keep the first 11 characters and add "-ust" (coreography, coreography-ust), so the first 11
// characters of the container's name identify them
const CONTAINER_THREAD_PREFIX_LENGTH = 11;

export function parseContainer(topic: string, msg: DiagnosticArrayMsg): ContainerSample {
  const executors: ContainerExecutor[] = [];
  const raw: { name: string; v: Map<string, string> }[] = [];

  for (const status of msg.status ?? []) {
    const v = toMap(status.values);
    if (v.has("tid")) {
      raw.push({ name: THREAD_NAME.exec(status.name)?.[1] ?? status.name, v });
    } else if (status.name.startsWith(EXECUTOR_PREFIX)) {
      executors.push({
        name: status.name.slice(EXECUTOR_PREFIX.length),
        cpuIds: v.get("cpu_ids") ?? "",
        cpu: toNumber(v.get("cpu_usage_percent")),
      });
    }
  }

  // an older container has no executor statuses, its threads only have names: an executor's threads
  // are named after it, everything else after the container
  const attributed = executors.length > 0;
  const container = topic.replace(/^\/diagnostics\//, "");
  const containerThreadPrefix = container.slice(0, CONTAINER_THREAD_PREFIX_LENGTH);
  const threads = raw.map(({ name, v }): ContainerThread => {
    let executor = v.get("executor") ?? "";
    const node = v.get("node") ?? "";
    let owner: ThreadOwner;
    if (node !== "") {
      owner = "node";
    } else if (executor !== "") {
      owner = "executor";
    } else if (name.startsWith("dds.")) {
      owner = "dds";
    } else if (!attributed && !name.startsWith(containerThreadPrefix)) {
      owner = "executor";
      executor = name;
    } else {
      owner = "container";
    }
    return {
      name,
      core: toNumber(v.get("cpu_core")),
      cpu: toNumber(v.get("cpu_usage_percent")),
      owner,
      executor,
      node,
    };
  });

  return {
    topic,
    container,
    threads,
    executors,
    attributed,
  };
}

const CORE_KEY = /^cpu(\d+)$/;

export function parseSystem(msg: DiagnosticArrayMsg): SystemSample {
  const sample: SystemSample = { cores: [] };
  for (const status of msg.status ?? []) {
    if (status.name !== "CPU Usage") {
      continue;
    }
    // a monitor may put other values in here (e.g. temperatures), only take the cpu keys
    for (const kv of status.values ?? []) {
      const core = CORE_KEY.exec(kv.key);
      if (core?.[1] != undefined) {
        sample.cores[Number(core[1])] = toNumber(kv.value);
      } else if (kv.key === "cpu") {
        sample.total = toNumber(kv.value);
      }
    }
  }
  // cores that weren't listed (shouldn't happen) count as idle
  for (let i = 0; i < sample.cores.length; i++) {
    sample.cores[i] ??= 0;
  }
  return sample;
}
