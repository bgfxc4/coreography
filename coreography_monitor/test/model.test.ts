// node --test, see "test" in package.json.
// fixtures/container_diagnostics.json is a real /diagnostics/coreography message from coreography
// running test components: "workers" (events) with node "worker", which starts its own thread
// (~30%) and burns ~20% in a timer, and "chatter" (singlethreaded) with ipc_pub + ipc_sub.

import assert from "node:assert/strict";
import { test } from "node:test";

import containerFixture from "./fixtures/container_diagnostics.json";
import { colorOf } from "../src/colors";
import { coreBreakdown } from "../src/model";
import { DiagnosticArrayMsg, ContainerSample, parseContainer, parseSystem } from "../src/parse";
import { addPlotPaths, corePlotPaths, PlotPath } from "../src/plot";

const TOPIC = "/diagnostics/coreography";
const containerMsg = containerFixture as DiagnosticArrayMsg;

// what a system monitor may publish: other values (temperatures) in "CPU Usage" too
const systemMsg: DiagnosticArrayMsg = {
  status: [
    { name: "System Temperatures", values: [{ key: "cpu-thermal", value: "45.0 C" }] },
    {
      name: "CPU Usage",
      values: [
        { key: "cpu-thermal", value: "45.0 C" },
        { key: "cpu", value: "12.5" },
        ...Array.from({ length: 20 }, (_, i) => ({ key: `cpu${i}`, value: "90.0" })),
      ],
    },
  ],
};

// a container without the executor/node attribution: only thread names
const legacyMsg: DiagnosticArrayMsg = {
  status: (containerMsg.status ?? [])
    .filter((s) => !s.name.startsWith("executor "))
    .map((s) => ({
      ...s,
      values: (s.values ?? []).filter((kv) => !["executor", "node"].includes(kv.key)),
    })),
};

function loadOf(msg: DiagnosticArrayMsg, label: string): number {
  return coreBreakdown([parseContainer(TOPIC, msg)])
    .flatMap((c) => c.segments)
    .filter((s) => s.label === label)
    .reduce((sum, s) => sum + s.cpu, 0);
}

function near(actual: number, expected: number, tolerance: number): void {
  assert.ok(Math.abs(actual - expected) < tolerance, `${actual} not near ${expected}`);
}

test("parses container threads and executors", () => {
  const parsed = parseContainer(TOPIC, containerMsg);
  assert.equal(parsed.container, "coreography");
  assert.equal(parsed.attributed, true);
  assert.deepEqual(
    parsed.executors.map((e) => [e.name, e.cpuIds]),
    [
      ["chatter", "process"],
      ["workers", "process"],
    ],
  );
  // the executor's total: its timer (~20%) and the thread its node started (~30%)
  near(parsed.executors.find((e) => e.name === "workers")?.cpu ?? 0, 50, 8);
  assert.equal(parsed.threads.find((t) => t.owner === "node")?.executor, "workers");
});

test("parses a system monitor's message", () => {
  const system = parseSystem(systemMsg);
  assert.equal(system.total, 12.5);
  assert.equal(system.cores.length, 20);
  assert.equal(system.cores[3], 90);
});

test("breaks every core down into container executors and everything else", () => {
  const parsed = parseContainer(TOPIC, containerMsg);
  const cores = coreBreakdown([parsed], parseSystem(systemMsg));
  assert.equal(cores.length, 20);
  const total = cores.reduce((s, c) => s + c.containerCpu, 0);
  near(
    total,
    parsed.threads.reduce((s, t) => s + t.cpu, 0),
    1e-9,
  );
  for (const core of cores) {
    assert.equal(
      core.segments.reduce((s, x) => s + x.cpu, 0),
      core.containerCpu,
    );
    assert.equal(core.other, Math.max(0, 90 - core.containerCpu));
  }
});

test("shows a node's own threads under the node, callbacks under the executor", () => {
  near(loadOf(containerMsg, "worker"), 30, 5);
  near(loadOf(containerMsg, "workers"), 20, 5);
});

test("counts dds and internal threads to the container itself", () => {
  const labels = new Set(
    coreBreakdown([parseContainer(TOPIC, containerMsg)]).flatMap((c) => c.segments.map((s) => s.label)),
  );
  for (const label of labels) {
    assert.ok(["chatter", "workers", "worker", "coreography"].includes(label), label);
  }
});

test("falls back to thread names for a container without attribution", () => {
  // the worker's own thread isn't known to belong to anyone any more
  near(loadOf(legacyMsg, "workers"), 20, 5);
  assert.equal(loadOf(legacyMsg, "worker"), 0);
  assert.ok(loadOf(legacyMsg, "coreography") >= 25);
});

test("plots a core's total and the executors pinned to it", () => {
  const pinned: ContainerSample = {
    ...parseContainer(TOPIC, containerMsg),
    executors: [
      { name: "control", cpuIds: "11", cpu: 47 },
      { name: "recorder", cpuIds: "process", cpu: 40 },
      { name: "split", cpuIds: "10,11", cpu: 30 },
    ],
  };
  const paths = corePlotPaths(11, "/diagnostic/system", [pinned], () => "#123456");
  assert.deepEqual(
    paths.map((p) => [p.label, p.value]),
    [
      ["cpu11", '/diagnostic/system.status[:]{name=="CPU Usage"}.values[:]{key=="cpu11"}.value'],
      [
        "control",
        '/diagnostics/coreography.status[:]{name=="executor control"}.values[:]{key=="cpu_usage_percent"}.value',
      ],
    ],
  );
  assert.equal(paths[1]?.color, "#123456");
  assert.deepEqual(
    corePlotPaths(3, undefined, [pinned], () => ""),
    [],
  );
});

test("adds plot paths to an existing Plot panel without duplicates", () => {
  const path = (value: string): PlotPath => ({
    value,
    enabled: true,
    timestampMethod: "receiveTime",
  });
  const existing = { paths: [path("/a")], minYValue: 0 };
  assert.deepEqual(addPlotPaths(existing, [path("/a"), path("/b")]), {
    paths: [path("/a"), path("/b")],
    minYValue: 0,
  });
  assert.deepEqual(addPlotPaths(undefined, [path("/a")]), { paths: [path("/a")] });
});

test("gives every name its own stable color", () => {
  assert.equal(colorOf("control", "light"), colorOf("control", "light"));
  assert.match(colorOf("control", "dark"), /^#[0-9a-f]{6}$/);
  const names = ["recorder", "can_driver", "state_estimator", "control", "driver", "motion_control"];
  assert.equal(new Set(names.map((n) => colorOf(n, "light"))).size, names.length);
});

test("handles empty messages", () => {
  assert.deepEqual(coreBreakdown([parseContainer(TOPIC, {})]), []);
  assert.deepEqual(parseSystem({}), { cores: [] });
});
