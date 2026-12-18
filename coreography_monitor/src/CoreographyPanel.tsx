import {
  Immutable,
  MessageEvent,
  PanelExtensionContext,
  SettingsTreeAction,
  Time,
} from "@foxglove/extension";
import {
  CSSProperties,
  MouseEvent as ReactMouseEvent,
  ReactElement,
  RefObject,
  useEffect,
  useLayoutEffect,
  useMemo,
  useRef,
  useState,
} from "react";
import { createRoot } from "react-dom/client";

import { colorOf as colorForName } from "./colors";
import { coreBreakdown, CoreLoad } from "./model";
import { DiagnosticArrayMsg, ContainerSample, parseContainer, parseSystem, SystemSample } from "./parse";
import { addPlotPaths, corePlotPaths } from "./plot";

type Config = { containerTopicPrefix: string; systemTopic: string };

const DEFAULT_CONFIG: Config = {
  containerTopicPrefix: "/diagnostics/coreography",
  systemTopic: "/diagnostic/system",
};

const STALE_AFTER_S = 3;
const MONO = "ui-monospace, SFMono-Regular, Menlo, Consolas, monospace";

type Stamped<T> = { sample: T; time: number };

function toSec(t: Time): number {
  return t.sec + t.nsec * 1e-9;
}

type Theme = {
  bg: string;
  fg: string;
  muted: string;
  track: string;
  other: string;
  warn: string;
};

const LIGHT: Theme = {
  bg: "#ffffff",
  fg: "#222222",
  muted: "#777777",
  track: "#f2f2f2",
  other: "#c8c8c8",
  warn: "#b35900",
};

const DARK: Theme = {
  bg: "#1a1a1a",
  fg: "#dddddd",
  muted: "#888888",
  track: "#242424",
  other: "#4a4a4a",
  warn: "#d9903a",
};

function useSize(ref: RefObject<HTMLElement>): { width: number; height: number } {
  const [size, setSize] = useState({ width: 0, height: 0 });
  useLayoutEffect(() => {
    const element = ref.current;
    if (!element) {
      return;
    }
    const measure = () => {
      setSize({ width: element.clientWidth, height: element.clientHeight });
    };
    // right away, the observer only reports after the next layout
    measure();
    const observer = new ResizeObserver(measure);
    observer.observe(element);
    return () => {
      observer.disconnect();
    };
  }, [ref]);
  return size;
}

// ---------------------------------------------------------------------------------- panel

function CoreographyPanel({ context }: { context: PanelExtensionContext }): ReactElement {
  const [config, setConfig] = useState<Config>(() => ({
    ...DEFAULT_CONFIG,
    ...(context.initialState as Partial<Config> | undefined),
  }));
  const [diagnosticTopics, setDiagnosticTopics] = useState<string[]>([]);
  const [containers, setContainers] = useState<Record<string, Stamped<ContainerSample>>>({});
  const [system, setSystem] = useState<Stamped<SystemSample> | undefined>();
  const [now, setNow] = useState<number | undefined>();
  const [colorScheme, setColorScheme] = useState<"dark" | "light">("light");
  const [renderDone, setRenderDone] = useState<(() => void) | undefined>();
  const configRef = useRef(config);
  configRef.current = config;

  useLayoutEffect(() => {
    context.onRender = (renderState, done) => {
      setRenderDone(() => done);

      if (renderState.didSeek === true) {
        setContainers({});
        setSystem(undefined);
      }
      if (renderState.colorScheme) {
        setColorScheme(renderState.colorScheme);
      }
      if (renderState.currentTime) {
        setNow(toSec(renderState.currentTime));
      }
      if (renderState.topics) {
        setDiagnosticTopics(
          renderState.topics
            .filter((t) => t.schemaName.endsWith("DiagnosticArray"))
            .map((t) => t.name),
        );
      }

      const frame = renderState.currentFrame as
        readonly Immutable<MessageEvent<DiagnosticArrayMsg>>[] | undefined;
      if (!frame || frame.length === 0) {
        return;
      }
      const { systemTopic, containerTopicPrefix } = configRef.current;
      const newContainers: Record<string, Stamped<ContainerSample>> = {};
      let newSystem: Stamped<SystemSample> | undefined;
      for (const event of frame) {
        const time = toSec(event.receiveTime);
        if (event.topic === systemTopic) {
          newSystem = { sample: parseSystem(event.message), time };
        } else if (event.topic.startsWith(containerTopicPrefix)) {
          newContainers[event.topic] = { sample: parseContainer(event.topic, event.message), time };
        }
      }
      if (Object.keys(newContainers).length > 0) {
        setContainers((previous) => ({ ...previous, ...newContainers }));
      }
      if (newSystem) {
        setSystem(newSystem);
      }
    };
    context.watch("topics");
    context.watch("currentFrame");
    context.watch("currentTime");
    context.watch("colorScheme");
    context.watch("didSeek");
  }, [context]);

  const subscribedTopics = useMemo(
    () =>
      diagnosticTopics.filter(
        (name) => name === config.systemTopic || name.startsWith(config.containerTopicPrefix),
      ),
    [diagnosticTopics, config],
  );
  useEffect(() => {
    context.subscribe(subscribedTopics.map((topic) => ({ topic })));
  }, [context, subscribedTopics]);

  useEffect(() => {
    context.saveState(config);
    context.updatePanelSettingsEditor({
      actionHandler: (action: SettingsTreeAction) => {
        if (action.action !== "update") {
          return;
        }
        const field = action.payload.path[1];
        if (field === "containerTopicPrefix" || field === "systemTopic") {
          setConfig((previous) => ({ ...previous, [field]: String(action.payload.value ?? "") }));
        }
      },
      nodes: {
        general: {
          label: "Topics",
          fields: {
            containerTopicPrefix: {
              label: "Container topics (prefix)",
              input: "string",
              value: config.containerTopicPrefix,
            },
            systemTopic: { label: "System topic", input: "string", value: config.systemTopic },
          },
        },
      },
    });
  }, [context, config]);

  useEffect(() => {
    renderDone?.();
  }, [renderDone]);

  const theme = colorScheme === "dark" ? DARK : LIGHT;
  const nameColor = (name: string) => colorForName(name, colorScheme);
  const containerSamples = useMemo(
    () =>
      Object.values(containers)
        .map((d) => d.sample)
        .sort((a, b) => a.topic.localeCompare(b.topic)),
    [containers],
  );
  const cores = useMemo(() => coreBreakdown(containerSamples, system?.sample), [containerSamples, system]);

  // a native Plot panel next to this one, like the Diagnostics panel opens it
  const openPlot = (core: number) => {
    const paths = corePlotPaths(
      core,
      system != undefined ? config.systemTopic : undefined,
      containerSamples,
      nameColor,
    );
    context.layout.addPanel({
      position: "sibling",
      type: "Plot",
      // deprecated because it only works for built-in panels, which Plot is: clicking another
      // core adds to the open Plot panel instead of opening one more
      // eslint-disable-next-line @typescript-eslint/no-deprecated
      updateIfExists: true,
      getState: (existingState?: unknown) => addPlotPaths(existingState, paths),
    });
  };

  const stale =
    now != undefined &&
    [system?.time, ...Object.values(containers).map((d) => d.time)].some(
      (t) => t != undefined && now - t > STALE_AFTER_S,
    );

  return (
    <div
      style={{
        background: theme.bg,
        color: theme.fg,
        height: "100%",
        padding: 8,
        boxSizing: "border-box",
        fontSize: 12,
        display: "flex",
        flexDirection: "column",
        gap: 6,
      }}
    >
      {cores.length === 0 ? (
        <div style={{ color: theme.muted }}>
          no data on {config.systemTopic} or {config.containerTopicPrefix}*
        </div>
      ) : (
        <>
          <CoreChart theme={theme} cores={cores} colorOf={nameColor} onOpenPlot={openPlot} />
          {stale && <div style={{ color: theme.warn }}>no new data</div>}
        </>
      )}
    </div>
  );
}

// ---------------------------------------------------------------------------------- bars

type Hover = { core: number; x: number; y: number };

function CoreChart(props: {
  theme: Theme;
  cores: CoreLoad[];
  colorOf: (name: string) => string;
  onOpenPlot: (core: number) => void;
}): ReactElement {
  const { theme, cores, colorOf, onOpenPlot } = props;
  const [hover, setHover] = useState<Hover | undefined>();
  const barsRef = useRef<HTMLDivElement>(null);
  const size = useSize(barsRef);
  const hovered = hover != undefined ? cores[hover.core] : undefined;

  const onMove = (core: number) => (event: ReactMouseEvent) => {
    const rect = barsRef.current?.getBoundingClientRect();
    if (rect) {
      setHover({ core, x: event.clientX - rect.left, y: event.clientY - rect.top });
    }
  };

  return (
    <div style={{ flex: 1, minHeight: 100, display: "flex", flexDirection: "column" }}>
      <div
        ref={barsRef}
        style={{ position: "relative", flex: 1, display: "flex", gap: 3 }}
        onMouseLeave={() => {
          setHover(undefined);
        }}
      >
        {cores.map((core) => (
          <div
            key={core.core}
            onMouseMove={onMove(core.core)}
            style={{
              flex: 1,
              minWidth: 10,
              background: theme.track,
              display: "flex",
              flexDirection: "column-reverse",
              outline: hover?.core === core.core ? `1px solid ${theme.muted}` : undefined,
            }}
          >
            {core.segments.map((s) => (
              <div
                key={s.key}
                style={{
                  height: `${Math.min(100, s.cpu)}%`,
                  background: colorOf(s.label),
                  borderTop: `1px solid ${theme.track}`,
                  boxSizing: "border-box",
                  flexShrink: 0,
                }}
              />
            ))}
            {core.other != undefined && core.other > 0 && (
              <div
                style={{
                  height: `${Math.min(100, core.other)}%`,
                  background: theme.other,
                  flexShrink: 0,
                }}
              />
            )}
          </div>
        ))}
        {hover != undefined && hovered != undefined && (
          <Tooltip
            theme={theme}
            core={hovered}
            colorOf={colorOf}
            x={hover.x}
            y={hover.y}
            width={size.width}
            height={size.height}
          />
        )}
      </div>
      <div style={{ display: "flex", gap: 3, marginTop: 3, fontFamily: MONO, fontSize: 11 }}>
        {cores.map((core) => (
          <div key={core.core} style={{ flex: 1, minWidth: 10, textAlign: "center" }}>
            <div style={{ color: theme.muted }}>{core.core}</div>
            <button
              type="button"
              title={`plot cpu${core.core}`}
              onClick={() => {
                onOpenPlot(core.core);
              }}
              style={{
                font: "inherit",
                border: "none",
                padding: "0 2px",
                cursor: "pointer",
                color: theme.fg,
                background: "transparent",
                textDecoration: "underline dotted",
              }}
            >
              {(core.system ?? core.containerCpu).toFixed(0)}
            </button>
          </div>
        ))}
      </div>
    </div>
  );
}

function Tooltip(props: {
  theme: Theme;
  core: CoreLoad;
  colorOf: (name: string) => string;
  x: number;
  y: number;
  width: number;
  height: number;
}): ReactElement {
  const { theme, core, colorOf, x, y, width, height } = props;
  const position: CSSProperties = {
    ...(x > width / 2 ? { right: width - x + 10 } : { left: x + 10 }),
    ...(y > height / 2 ? { bottom: height - y + 10 } : { top: y + 10 }),
  };
  const rows: { key: string; label: string; cpu: number; color: string }[] = core.segments.map(
    (s) => ({ key: s.key, label: s.label, cpu: s.cpu, color: colorOf(s.label) }),
  );
  if (core.other != undefined) {
    rows.push({ key: "other", label: "other", cpu: core.other, color: theme.other });
  }
  const value = { textAlign: "right", paddingLeft: 12 } as const;
  return (
    <div
      style={{
        position: "absolute",
        ...position,
        zIndex: 10,
        pointerEvents: "none",
        background: theme.bg,
        border: `1px solid ${theme.muted}`,
        padding: "3px 6px",
        fontFamily: MONO,
        fontSize: 11,
        whiteSpace: "nowrap",
      }}
    >
      <table style={{ borderCollapse: "collapse" }}>
        <tbody>
          <tr style={{ fontWeight: 700 }}>
            <td colSpan={2}>cpu{core.core}</td>
            <td style={value}>{(core.system ?? core.containerCpu).toFixed(1)}%</td>
          </tr>
          {rows.map((row) => (
            <tr key={row.key}>
              <td style={{ paddingRight: 4 }}>
                <span
                  style={{ display: "inline-block", width: 7, height: 7, background: row.color }}
                />
              </td>
              <td>{row.label}</td>
              <td style={value}>{row.cpu.toFixed(1)}%</td>
            </tr>
          ))}
        </tbody>
      </table>
    </div>
  );
}

export function initCoreographyPanel(context: PanelExtensionContext): () => void {
  const root = createRoot(context.panelElement);
  root.render(<CoreographyPanel context={context} />);
  return () => {
    root.unmount();
  };
}
