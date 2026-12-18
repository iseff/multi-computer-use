# Deskchoir

![Deskchoir with two drafts and independent questions](assets/deskchoir.png)

An experiment in multiplayer computer use for Omarchy. Two local AI workers draft in parallel. You can edit either document, answer a question, or pause one worker while the other continues. This first build is a shared writing workspace. It cannot operate arbitrary host apps.

## Try it

Open **Deskchoir** in the app launcher or run `deskchoir`. Keep the example prompts or write your own. Choose **Start both** or press **Ctrl+Enter**. Each worker writes a short batch and may ask a question. Type in either shared draft while output arrives. Each verified paragraph is appended, leaving your selection in place.

- Click a question or press **Ctrl+1** for Alpha, **Ctrl+2** for Beta or **Ctrl+3** for both. Type in the bottom field, or use Omarchy dictation with **Alt+Space**, then press **Enter**.
- A prefix overrides the selected recipient. Try “Alpha, use Detroit” or “Beta, start at nine”. Sending to both shares your message with both workers.
- “Pause Alpha” and “Resume both” control writing. Pause takes effect between paragraphs. A busy worker declines other commands and leaves the message in the box.
- Edit the task to clear a pending question. Clear the draft yourself for a fresh start. **Copy** sends the draft to the system clipboard.
- Closing the window ends both processes. Tasks, drafts and open questions are saved locally in `$XDG_DATA_HOME/deskchoir/drafts.json` (normally `~/.local/share/deskchoir/drafts.json`). Use one instance at a time. Unsent commands and in-progress generations are transient.

## How it works

Qt Quick provides separate editors for the human. The coordinator sends each task, its last 6,000 draft characters, any pending question and your reply to local Ollama at `127.0.0.1:11434` using `qwen3:8b`. Model inference can queue even when the input channels are independent. The model sees the draft at the start of its turn. Edits made during generation become context on the next turn.

The first request starts a disposable Hyprland session under headless Sway in Bubblewrap. The sandbox has its own network namespace, private home and runtime, no host desktop socket, and access to a GPU render node. A test adapter requests xdg-shell 6 in the headless Sway parent only. Nothing loads into the host compositor.

Each worker uses a separate Cua Driver daemon with its own home and socket. Cua sends background keystrokes to a dedicated Foot window running a literal text receiver. There is no shell interpreting model output. The visible typing preview comes from the terminal. Only an exact readback and successful driver result can append text. A mismatch stops that channel until restart. No automatic replay or foreground fallback.

This prototype supports short printable ASCII paragraphs through Cua. Human edits can use Unicode. Voice uses your configured desktop dictation service and its privacy settings. Deskchoir does not continuously listen or synthesize speech. See [the investigation](CUA-FINDINGS.md) for the limits on shared input.

## Build and verify

Tested on ARM64 Omarchy 4.6.1 with Hyprland 0.57.2. Requires the matching Hyprland headers and compiler, CMake, Ninja, pkg-config, Qt 6 Quick, Quick Controls, SVG, Wayland and Test, Git, pacman with Omarchy's cua-driver-bin package, curl, bsdtar, Bubblewrap, D-Bus, Sway with wlroots, Foot, Python 3, and a local Ollama server with qwen3:8b. The default render device is `/dev/dri/renderD128`. Override with `DESKCHOIR_RENDER_NODE` if needed.

```sh
bin/prepare
bin/test
timeout 60 python tests/parallel.py
cmake --install build --prefix ~/.local
```

`bin/prepare` fetches a pinned Cua revision, builds and tests the plugin, and extracts a repository-checksummed driver into the ignored `.runtime` directory. Run it again and reinstall after Hyprland or toolchain changes. It does not modify system packages. The runtime test verifies overlapping text input and application readback without a model. The offscreen Qt tests exercise editing, selection, keyboard navigation, routing, persistence, pause and failed delivery.
