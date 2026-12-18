# Deskchoir

![Five workspaces in Deskchoir](assets/deskchoir.png)

Deskchoir is a local multiplayer writing prototype for Omarchy. Create as many named workspaces as you need, work in any draft while the AI writes, and answer questions from a shared inbox. Each active workspace has a private desktop, a Cua Driver process and its own input. Workers can add short paragraphs to their documents. They cannot operate arbitrary applications on your host.

## Getting started

Open **Deskchoir** in the launcher or run `deskchoir`. Press **Ctrl+N** to create a workspace. Give it a name and a task, then choose **Run**. **Run all** (Ctrl+Enter) starts idle workspaces with tasks, skipping sleeping workers and unanswered questions. Click **•••** to rename a workspace or remove an idle one with confirmation.

Select a workspace in the sidebar to bring it into view. The draft is always editable. Verified paragraphs arrive at the end without taking over the editor selection. The worker sees your changes the next time it generates text.

## Inbox and voice commands

Press **Ctrl+I** for the inbox. Click **Reply** to select the right workspace and focus the command field. **Ctrl+L** focuses the field directly. **Ctrl+1** through **Ctrl+9** address the first nine workspaces. **Ctrl+0** addresses all. Select any other workspace by name.

Use Omarchy dictation with **Alt+Space** or type a command, then press **Enter**. The English commands below use example names.

| Command | Result |
| --- | --- |
| New workspace Travel | Creates an idle workspace |
| New workspace Budget, draft a cost estimate | Creates a workspace and queues the task |
| Open Travel | Selects Travel |
| Run Travel | Queues its task |
| Sleep Travel | Suspends only Travel |
| Resume Travel | Wakes Travel and continues unfinished work |
| Open inbox | Shows questions from all workers |
| Budget, allow 200 per person | Sends an answer to Budget |
| Sleep all / Resume all | Controls all workers together |

Otherwise, text goes to the selected recipient. A workspace name at the start of a message can override the selection. A broadcast shares the same instruction with every workspace. If any recipient is busy or asleep, no part of the broadcast is sent. Dictation uses your configured desktop service. Deskchoir does not continuously listen or synthesize speech.

## Scheduling and recovery

Workspaces have no fixed count limit. By default Deskchoir admits one active job per two logical CPUs, with at least one CPU slot. Set `DESKCHOIR_JOBS=3 deskchoir` to choose a different concurrency budget. At admission the scheduler also checks available memory, reserving 1.5 GiB for the host and estimating 768 MiB per additional job. These are scheduling heuristics, not hard memory limits. Queued jobs run in arrival order. Ollama may serialize inference.

Sleeping workers release their desktop after the current paragraph. A pending generation is cancelled and regenerated on resume. A completed plan continues at the first uncommitted paragraph. Closing the app saves the task, draft, pending question and unfinished batch for each workspace. Unfinished batches reopen asleep. Unsent text still in the command field is transient.

Use one instance at a time. State lives in `$XDG_DATA_HOME/deskchoir/drafts.json` (normally `~/.local/share/deskchoir/drafts.json`). On first launch with old Alpha and Beta data, Deskchoir copies the old file to `drafts.json.v1` before saving in the new format.

## Runtime

Each worker sends its task, the last 6,000 characters of its draft, the pending question and your reply to local Ollama at `127.0.0.1:11434` using `qwen3:8b`. Human edits can use Unicode. Generated paragraphs must use printable ASCII.

Every active job starts a disposable Hyprland session under headless Sway in Bubblewrap with a private network namespace, runtime directory, home, and GPU render node access. A compatibility adapter requests xdg-shell 6 in the headless parent. Nothing loads into the host compositor. The Cua plugin's two-seat limit applies separately inside each desktop. Deskchoir uses one agent seat per desktop.

Cua types into a dedicated Foot window running a literal text receiver. The preview comes from the terminal. Only an exact readback and a successful driver result append text. A mismatch stops that workspace without replay or foreground fallback. See the [initial investigation](CUA-FINDINGS.md) for the underlying input limitations.

## Build and verify

Tested on ARM64 Omarchy 4.6.1 with Hyprland 0.57.2. Requires the matching Hyprland headers and compiler, CMake, Ninja, pkg-config, Qt 6 Quick, Quick Controls, SVG, Wayland and Test, Git, pacman with Omarchy's cua-driver-bin package, curl, bsdtar, Bubblewrap, D-Bus, Sway with wlroots, Foot, Python 3, and a local Ollama server with qwen3:8b. The default render device is `/dev/dri/renderD128`. Override with `DESKCHOIR_RENDER_NODE` if needed.

```sh
bin/prepare
bin/test
timeout 60 python tests/parallel.py
cmake --install build --prefix ~/.local
```

`bin/prepare` fetches a pinned Cua revision, builds and tests the plugin, and extracts a repository-checksummed driver into the ignored `.runtime` directory. Run it again and reinstall after Hyprland or toolchain changes. It does not modify system packages. The runtime test verifies overlapping text input and application readback across three isolated desktops without a model. The offscreen Qt tests exercise editing, selection, keyboard navigation, routing, persistence, pause and failed delivery.
