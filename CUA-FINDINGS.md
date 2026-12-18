# Cua on Hyprland · 18 December 2026

Cua can support one person and two agents working in separate native Wayland clients on the same desktop. For simultaneous edits to the same content, use separate clients backed by the application's collaboration protocol. Cua rejects competing background input to the same Wayland client, which can own several windows.

## What ran

- Omarchy 4.6.1-1, Arch Linux ARM aarch64, Hyprland 0.57.2-12.1 (11cbc6c5), GCC 16.1.1.
- [Plugin source pinned to e307416](https://github.com/trycua/cua/tree/e3074163fb2cf10deaa868175044567357d36eab/libs/cua-driver/hyprland-plugin) built with CMake and Ninja in Release mode, CUA_HYPRLAND_INPUT=ON, CUA_HYPRLAND_EXPECTED_VERSION=0.57.2, BUILD_TESTING=ON. All 24 CTest cases passed. The plugin reported an exact ABI match. The default build only supports discovery.
- Omarchy's cua-driver-bin 0.47.5-1 aarch64 archive matched the local package database SHA-256. The archive contains the driver but no Hyprland plugin. Used the extracted executable without installing it.
- Disposable Bubblewrap namespace with a private runtime directory, home, D-Bus session, no network, and only the GPU render node exposed from the host graphics devices. Nested Hyprland under headless Sway. The parent needed a test-only shim asking wlroots for xdg-shell v6 because stock Sway advertised v5. The Hyprland binary and Cua plugin source were unmodified. The upstream headless harness was adapted to retain the parent Wayland display. No live desktop plugins or configuration were changed.

## Measurements

Two simultaneous type_text calls used distinct session names and separate Foot processes. A third Foot window held focus and received a simulated user's typing via wtype. Each terminal recorded every byte with a monotonic timestamp, measured relative to the first user keystroke. Each agent sent 15 copies of its word (alpha or beta) followed by Return. The user sent three copies of human followed by Return. All 12 terminal outputs matched byte for byte across the four timed runs. The user's terminal remained active at the end of each run.

| Driver setup | Run | Agent A, ms | Agent B, ms | Overlap, ms |
|---|---|---:|---:|---:|
| One daemon, two session names | 1 | 135–2028 | 2030–3545 | 0 |
| One daemon, two session names | 2 | 135–2029 | 2030–3545 | 0 |
| Two daemons, separate homes and sockets | 1 | 136–2030 | 137–1651 | 1515 |
| Two daemons, separate homes and sockets | 2 | 138–2034 | 137–1656 | 1518 |

These are input delivery intervals for this build and workload. The test does not establish a general speedup for AI tasks. Both sessions shared one Hyprland instance. The two input channels are temporary reservations, not permanent thread identities.

## Interference and recovery

Two direct protocol runs verified that a competing agent received `agent_target_busy`. After primary keyboard focus moved to agent A's terminal, the plugin rejected both its previously authorized keystroke and a new target request with `primary_target_busy`. B successfully entered another line. After focus moved away, A obtained fresh permission and entered another line. The harness explicitly requested that retry.

The [conflict check](https://github.com/trycua/cua/blob/e3074163fb2cf10deaa868175044567357d36eab/libs/cua-driver/hyprland-plugin/src/input_experiment.cpp#L611-L639) covers pointer focus as well as keyboard focus and compares Wayland client connections. The [protocol](https://github.com/trycua/cua/blob/e3074163fb2cf10deaa868175044567357d36eab/libs/cua-driver/hyprland-plugin/protocol/cua-input-v3.md) documents cancellation and input state changes.

In a separate stress check with one daemon, the virtual user keyboard disconnected during typing. One request reported `text_interrupted` and a terminal captured a partial prefix. Inspect the result before resuming. Never blindly replay a failed typing request or automatically switch to foreground input.

## Product implications

Keep one driver process per concurrently active agent, with a maximum of two raw background input streams per tested compositor. Queue extra input requests. Track task state separately from input ownership. When a target becomes busy, keep unrelated work running and have the affected agent observe fresh state before acting again.

For shared documents, test two collaborative clients with independent selections. For Chromium or Electron, use browser automation where available. Cua's [support matrix](https://cua.ai/docs/cua-driver/concepts/platform-support) lists limitations for Chromium, Electron, Qt 6 keyboard input and XWayland. The local tests covered Foot, window discovery, screenshot capture, clicks and typing. They did not test a physical user, concurrent physical mouse gestures, real AI models, voice routing or general application compatibility.
