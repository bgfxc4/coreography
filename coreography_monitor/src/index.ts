import { ExtensionContext } from "@foxglove/extension";

import { initCoreographyPanel } from "./CoreographyPanel";

export function activate(extensionContext: ExtensionContext): void {
  extensionContext.registerPanel({ name: "coreography", initPanel: initCoreographyPanel });
}
