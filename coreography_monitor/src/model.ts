// Turns parsed samples into the per-core chart: for every core, how much each container executor and
// node used there, plus everything else from the system monitor's diagnostics.

import { ContainerSample, ContainerThread, SystemSample } from "./parse";

export type CoreSegment = {
  // unique across all containers and stable from sample to sample
  key: string;
  container: string;
  // - executor name: the executor's own threads, i.e. the callbacks of its nodes
  // - node name: threads the node started itself (CAN threads, drivers, ...)
  // - the container's name: its threads outside executors (dds, main, ...)
  label: string;
  cpu: number;
};

export type CoreLoad = {
  core: number;
  // the whole core from the system monitor, undefined without it
  system?: number;
  segments: CoreSegment[];
  containerCpu: number;
  // system minus the containers: other processes, interrupts, ...
  other?: number;
};

function labelOf(thread: ContainerThread, container: string): string {
  if (thread.owner === "dds" || thread.owner === "container" || thread.executor === "") {
    return container;
  }
  return thread.owner === "node" ? thread.node : thread.executor;
}

// Which container executors ran on which core, by the core each thread last ran on. Exact for
// threads pinned to one core, a snapshot for threads allowed on several.
export function coreBreakdown(samples: readonly ContainerSample[], system?: SystemSample): CoreLoad[] {
  let count = system?.cores.length ?? 0;
  for (const sample of samples) {
    for (const thread of sample.threads) {
      count = Math.max(count, thread.core + 1);
    }
  }

  const cores: CoreLoad[] = [];
  for (let core = 0; core < count; core++) {
    cores.push({ core, system: system?.cores[core], segments: [], containerCpu: 0 });
  }

  for (const sample of samples) {
    for (const thread of sample.threads) {
      const core = cores[thread.core];
      if (core == undefined || thread.cpu <= 0) {
        continue;
      }
      const label = labelOf(thread, sample.container);
      const key = `${sample.topic}|${label}`;
      let segment = core.segments.find((s) => s.key === key);
      if (segment == undefined) {
        segment = { key, container: sample.container, label, cpu: 0 };
        core.segments.push(segment);
      }
      segment.cpu += thread.cpu;
      core.containerCpu += thread.cpu;
    }
  }

  for (const core of cores) {
    core.segments.sort((a, b) => b.cpu - a.cpu);
    if (core.system != undefined) {
      // both are sampled once per second, but not at the same time: clamp
      core.other = Math.max(0, core.system - core.containerCpu);
    }
  }
  return cores;
}
