// Message paths for Foxglove's own Plot panel, the same kind the Diagnostics panel opens for a
// value: <topic>.status[:]{name=="..."}.values[:]{key=="..."}.value (the Plot panel parses
// numeric strings).

import { ContainerSample } from "./parse";

export type PlotPath = {
  value: string;
  enabled: boolean;
  timestampMethod: "receiveTime";
  label?: string;
  color?: string;
};

function diagnosticValuePath(topic: string, statusName: string, key: string): string {
  return `${topic}.status[:]{name=="${statusName}"}.values[:]{key=="${key}"}.value`;
}

// A core's total load from the system monitor, plus one line per executor pinned to that core
// (its own threads and the ones its nodes started). Executors on several cores or the process
// cpus have no per-core value and are left out.
export function corePlotPaths(
  core: number,
  systemTopic: string | undefined,
  samples: readonly ContainerSample[],
  colorOf: (name: string) => string,
): PlotPath[] {
  const paths: PlotPath[] = [];
  if (systemTopic != undefined) {
    paths.push({
      value: diagnosticValuePath(systemTopic, "CPU Usage", `cpu${core}`),
      enabled: true,
      timestampMethod: "receiveTime",
      label: `cpu${core}`,
    });
  }
  for (const sample of samples) {
    for (const executor of sample.executors) {
      if (executor.cpuIds !== String(core)) {
        continue;
      }
      paths.push({
        value: diagnosticValuePath(sample.topic, `executor ${executor.name}`, "cpu_usage_percent"),
        enabled: true,
        timestampMethod: "receiveTime",
        label: executor.name,
        color: colorOf(executor.name),
      });
    }
  }
  return paths;
}

// Adds paths to a Plot panel's state, keeping what's there, like the Diagnostics panel does
export function addPlotPaths(existingState: unknown, paths: readonly PlotPath[]): unknown {
  const state = (existingState ?? {}) as { paths?: PlotPath[] };
  const existing = Array.isArray(state.paths) ? state.paths : [];
  const known = new Set(existing.map((p) => p.value));
  return { ...state, paths: [...existing, ...paths.filter((p) => !known.has(p.value))] };
}
