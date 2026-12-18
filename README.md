# Deskchoir

Deskchoir runs multiple AI workers in private Linux desktops on Omarchy. You can use your desktop, join a worker’s window, or answer a question in the shared inbox while others keep working.

![Three live workspaces in Deskchoir](assets/desktops.png)

## Try it

Open **Deskchoir** from the launcher and click **Try 3 desktops** or press **Ctrl+Shift+D**. This creates three new workspaces. Chromium visits a public Detroit–Boston schedule on FlightsFrom, LibreOffice Calc builds a sample trip budget, and Folio moves a sample ticket into a Travel folder. The demo uses new files. It makes no reservations.

Click a screenshot or **Join** to open that desktop in a separate window. You can join several at once. Click and type in the viewer. Scroll sends arrow keys. The viewer keeps the previous frame visible while the next one loads. It refreshes a few times a second and supports left clicks and common key combinations. It has no drag, right-click, audio or host clipboard bridge.

**Hold agent** pauses decisions after the current action and keeps human input active. **Leave** closes the viewer. **Stop** ends that desktop, including unsaved changes. Save manual edits first. Each desktop has a separate keyboard and pointer. Within one desktop, human and agent actions take turns on the same input stream. A human edit invalidates a pending decision. Browser and Files read the desktop again. Writer and Calc hand documents back for review to avoid writing over your changes. Other desktops keep running.

## Your own tasks

Press **Ctrl+N**, name the workspace and describe the result you want. Press **Run**. The local model calls `list_apps` on the private desktop and chooses a launcher from the results using your task and any reply. Deskchoir checks the selected ID against the installed launchers again at launch. You can name the app directly, for example “Open LibreOffice and create a press release for Deskchoir.” You can change tasks in the same workspace. Each new run makes a fresh choice. Use **•••** to rename the workspace.

The catalog comes from GIO’s graphical desktop entries under `/usr/share/applications` that are executable in the sandbox. Hidden launchers, terminal-only commands, personal launchers and apps outside the sandbox are excluded. Installed apps can still require host services or hardware that the private desktop cannot access. To inspect the current catalog run `runtime/sandbox --list-apps` from the repository.

| App | What it can do |
| --- | --- |
| Chromium | Read up to six public HTTPS URLs in Chromium, find text, scroll and answer with an excerpt and source. Include the full URL in your task. JavaScript is disabled in the research profile. Some pages need scripts or additional domains. Verify the model’s interpretation of the excerpt. |
| LibreOffice Writer | Create a new editable `.odt` document with a heading and short paragraphs. The agent pastes plain text through the private clipboard, saves in Writer and checks the saved text after each section. |
| LibreOffice Calc | Type a small plain table into a new spreadsheet and save and read back each row. Use up to six columns and 14 data rows, short English labels and positive numbers. Formulas and styling are unsupported. |
| Files | Use Folio to create folders and move individual files from the workspace root into them. Click **Folder** and add copies before starting. Use simple, distinct names. The worker checks the clipboard selection and resulting path. |
| Other graphical apps | Launch using the installed desktop entry. The agent can inspect screen text, click unique visible labels, type and send shortcuts for up to ten actions. Check results in **Join**. These apps use a disposable folder and have no external network access. |
| Deskchoir Draft | Add short paragraphs to a shared editor. The editor stays editable during generation. |

**Folder** opens the persistent workspace directory, including Writer documents and Calc’s flat OpenDocument spreadsheets. Each office run creates a fresh file. Save any manual edits before leaving. Removing a workspace leaves its files on disk. Keep originals outside these folders. Chromium has a separate disposable download directory.

**Run** starts one task. **Run all** (Ctrl+Enter) starts eligible tasks. Leave a joined desktop before running another task there. A completed desktop stays available until you stop it, run a new task or another queued workspace needs the slot. Joined desktops are pinned.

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

Sleep holds an active GUI worker in place. For drafts, sleeping workers release their desktop after the current paragraph. A pending generation is cancelled and regenerated on resume. A completed plan continues at the first uncommitted paragraph. Closing the app saves the task, draft, pending question and unfinished batch for each workspace. Unfinished draft batches reopen asleep. Interrupted GUI tasks require a new run to avoid replaying writes. Unsent text still in the command field is transient.

Use one instance at a time. Files live under `$XDG_DATA_HOME/deskchoir/workspaces/<id>/`. State lives in `$XDG_DATA_HOME/deskchoir/drafts.json` (normally `~/.local/share/deskchoir/drafts.json`). On first launch with old Alpha and Beta data, Deskchoir copies the old file to `drafts.json.v1` before saving in the new format.

## Runtime

The local controller sends the task and relevant observations to Ollama at `127.0.0.1:11434` using `qwen3:8b`. The model reads text extracted from screenshots and application state, including page selections, filenames or saved cells. It chooses among constrained actions. The launcher accepts a desktop ID from the catalog and takes no command line from the model. As with manual input, entering text into a terminal can run commands within the sandbox. Generated content can still be incorrect. The GUI verifies delivery and the application state, not factual accuracy.

Each job starts Hyprland under headless Sway inside Bubblewrap with a private network namespace, runtime directory, home and GPU render node access. A compatibility adapter requests xdg-shell 6 in the parent. Nothing loads into the host compositor. Cua and wtype operate on the private display. Draft mode uses the Cua background seat with terminal readback. See the [initial investigation](CUA-FINDINGS.md).

Chromium has a fresh profile and a local HTTPS tunnel restricted to public addresses for the exact hosts in the task or reply. It can send traffic to those hosts. The tunnel does not inspect HTTPS contents or limit HTTP methods. Use trusted public pages only. Only Files, Writer and Calc get a writable mount of their workspace folder. This experimental boundary shares the host kernel and GPU. Avoid untrusted documents and sensitive data.

## Build and verify

Tested on ARM64 Omarchy 4.6.1 with Hyprland 0.57.2. Requires the matching Hyprland headers and compiler, CMake, Ninja, pkg-config, Qt 6.8 or newer with Quick, Quick Controls, SVG, Wayland and Test, Git, pacman with Omarchy's cua-driver-bin package, curl, bsdtar, Bubblewrap, D-Bus, Sway with wlroots, Foot, Chromium, LibreOffice with GTK 3, Folio, socat, grim, wtype, wl-clipboard, Tesseract with English data, Python 3 with PyGObject and GIO, and a local Ollama server with qwen3:8b. The default render device is `/dev/dri/renderD128`. Override with `DESKCHOIR_RENDER_NODE` if needed.

```sh
bin/prepare
bin/test
python tests/agent_test.py
timeout 60 python tests/parallel.py
timeout 90 python tests/computer.py --online
cmake --install build --prefix ~/.local
```

`bin/prepare` fetches a pinned Cua revision, builds and tests the plugin, and extracts a repository-checksummed driver into the ignored `.runtime` directory. Run it again and reinstall after Hyprland or toolchain changes. It does not modify system packages. Omit `--online` to skip the public browser request. The computer test exercises desktop snapshots, app discovery, generic launching when Calculator is installed, a file move, saved Writer text, saved cells and joined input. The parallel test verifies overlapping text input and application readback across three isolated desktops without a model. The offscreen Qt tests exercise editing, selection, keyboard navigation, routing, persistence, pause and failed delivery.
