# Deskchoir

Deskchoir runs multiple AI workers in private Linux desktops on Omarchy. You can use your desktop, join a worker’s window, or answer a question in the shared inbox while others keep working.

![Three live workspaces in Deskchoir](assets/desktops.png)

## Install the Linux alpha

[Watch the two-minute demo](https://github.com/iseff/multi-computer-use/releases/download/v0.1.0-alpha.1/deskchoir-demo.mp4) · [Release notes](https://github.com/iseff/multi-computer-use/releases/tag/v0.1.0-alpha.1) · [MIT license](LICENSE)

Use an Omarchy desktop with a working render node. Tested on ARM64 Omarchy 4.6.1 and Hyprland 0.57.2. Other distributions and compositor versions are untested. This alpha can change files. Work with copies and trusted public pages.

```sh
curl -fsSL https://raw.githubusercontent.com/iseff/multi-computer-use/v0.1.0-alpha.1/bin/install | bash
```

[Read the installer](bin/install) before running it. As your normal desktop user, it installs missing packages with sudo, fetches the tagged source, builds the Cua plugin against your Hyprland headers and installs into `~/.local`. It uses an existing local Ollama service or enables the system service and downloads qwen3:8b (about 5 GB). Allow additional disk space for compilation. For cloud-only use, pipe into `DESKCHOIR_LOCAL=0 bash` and choose a provider for each workspace. From a checkout, run `bin/install` to build that checkout instead.

## Try it

Open **Deskchoir** from the launcher and click **Try 3 desktops** or press **Ctrl+Shift+D**. This creates three new workspaces. Chromium visits a public Detroit–Boston schedule on FlightsFrom, LibreOffice Calc builds a sample trip budget, and Folio moves a sample ticket into a Travel folder. The demo uses new files. It makes no reservations.

Click a screenshot or **Join** to open that desktop in a separate window. You can join several at once. Click and type in the viewer. Scroll sends arrow keys. The viewer keeps the previous frame visible while the next one loads. Joined windows request frames more often than grid previews. Actual speed depends on GPU and CPU load. The viewer supports left clicks and common key combinations. It has no drag, right-click, audio or host clipboard bridge.

**Hold agent** pauses decisions after the current action and keeps human input active. **Leave** closes the viewer. **Stop** ends that desktop, including unsaved changes. Save manual edits first. Each desktop has a separate keyboard and pointer. Within one desktop, human and agent actions take turns on the same input stream. A human edit invalidates a pending decision. Browser and Files read the desktop again. Writer and Calc save and re-read your edits after a quiet interval. They append remaining paragraphs or rows. Keep edits in the original document and use adjacent rows. Check the result before relying on it. In cloud mode a new screenshot replaces any pending decision. Other desktops keep running.

## Your own tasks

Press **Ctrl+N**, name the workspace and describe the result you want. Press **Run**. By default the local model calls `list_apps` on the private desktop and chooses a launcher from the results using your task and any reply. Deskchoir checks the selected ID against the installed launchers again at launch. You can name the app directly, for example “Open LibreOffice and create a press release for Deskchoir.” You can change tasks in the same workspace. Each new run makes a fresh choice. Use **•••** to rename the workspace.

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

## Optional hosted computer use

Use **New workspace** or **••• → Computer use**. Stop an open desktop first. Local is the default. Choosing a hosted provider opts this workspace into sending the task, replies, installed app catalog, recent actions and screenshots to that provider when run. This includes anything you type or display while joined. **Run all** and broadcasts include eligible hosted workspaces. Change back to Local before running private tasks.

| Provider | Key in the launch environment | Default model | Optional model override |
| --- | --- | --- | --- |
| [OpenAI](https://developers.openai.com/api/docs/guides/tools-computer-use) | `OPENAI_API_KEY` | `gpt-6.2-sol` | `DESKCHOIR_OPENAI_MODEL` |
| [Anthropic](https://platform.claude.com/docs/en/agents-and-tools/tool-use/computer-use-tool) | `ANTHROPIC_API_KEY` | `claude-opus-5-5` | `DESKCHOIR_ANTHROPIC_MODEL` |
| [Gemini](https://ai.google.dev/gemini-api/docs/computer-use) | `GEMINI_API_KEY` | `gemini-helium` | `DESKCHOIR_GEMINI_MODEL` |

For a launcher-friendly setup, run `deskchoir-key OpenAI`, `deskchoir-key Anthropic` or `deskchoir-key Gemini` and enter the key at the hidden prompt. This requires a working Secret Service keyring. To remove a key, run `secret-tool clear service deskchoir provider OpenAI` with the matching provider name. Environment variables take precedence. The controller keeps credentials outside workspace files and the private desktop.

Hosted workspaces can run without Ollama. The controller requests an installed app ID, checks it and opens the app, then sends a PNG for each decision. Only the first proposed action is considered. Open **Inbox** to allow a single input or decline and end the run. Joining and editing invalidates stale proposals. Supported inputs include left click, double click, text, common shortcuts and vertical paging. Unsupported actions and provider safety challenges stop the run. Read-only screenshot and wait requests continue automatically within the limit. Check the on-screen result yourself. Hosted completion reports come from the model.

The budget reserves 10 US cents per API request as a rough estimate. The default 100 cents allows ten calls per run, including app selection. Deskchoir enforces the request count. Prices vary by model and token use, so actual charges may exceed the estimate. Use provider billing controls for a monetary limit. Provider terms and data retention policies apply. The alpha was tested with simulated responses and real desktop input. Live model availability and compatibility remain unverified.

## Inbox and voice commands

Press **Ctrl+I** for the inbox. Click **Reply** to select the right workspace and focus the command field. **Ctrl+L** focuses the field directly. **Ctrl+1** through **Ctrl+9** address the first nine workspaces. **Ctrl+0** addresses all. Select any other workspace by name.

Click **Mic** or press **Ctrl+Space** in the main window to record. Press again to finish. Recording stops after 45 seconds. Review the transcript in the command field, then press **Enter**. This uses PipeWire and your existing Superwhisper configuration, which may send audio to a cloud service. Deskchoir deletes its temporary WAV after transcription. You can also use Omarchy dictation with **Alt+Space** or type directly. The English commands below use example names.

| Command | Result |
| --- | --- |
| New workspace Travel | Creates an idle workspace |
| New workspace Budget, draft a cost estimate | Creates a workspace and queues the task |
| Open Travel | Selects Travel |
| Run Travel | Queues its task |
| Sleep Travel | Suspends only Travel |
| Resume Travel | Wakes Travel and continues unfinished work |
| Open inbox | Shows questions from all workers |
| Tell Research to focus on direct flights | Redirects an active GUI worker in Research after its current action, or queues guidance for an idle workspace |
| Budget, allow 200 per person | Sends an answer to Budget |
| Sleep all / Resume all | Controls all workers together |

Use the exact workspace name after “Tell”. Guidance keeps the active app and the original browser host allowlist. Run a fresh task to change either. Otherwise, text goes to the selected recipient. A workspace name at the start of a message can override the selection. A broadcast shares the same instruction with every workspace. If any recipient is busy or asleep, no part of the broadcast is sent. Dictation uses your configured desktop service. Deskchoir does not continuously listen or synthesize speech.

## Scheduling and recovery

Workspaces have no fixed count limit. By default Deskchoir admits one active job per two logical CPUs, with at least one CPU slot. Set `DESKCHOIR_JOBS=3 deskchoir` to choose a different concurrency budget. At admission the scheduler also checks available memory, reserving 1.5 GiB for the host and estimating 768 MiB per additional job. These are scheduling heuristics, not hard memory limits. Queued jobs run in arrival order. Ollama may serialize inference.

Sleep holds an active GUI worker in place. For drafts, sleeping workers release their desktop after the current paragraph. A pending generation is cancelled and regenerated on resume. A completed plan continues at the first uncommitted paragraph. Closing the app saves the task, draft, pending question and unfinished batch for each workspace. Unfinished draft batches reopen asleep. Interrupted GUI tasks require a new run to avoid replaying writes. Unsent text still in the command field is transient.

Use one instance at a time. Files live under `$XDG_DATA_HOME/deskchoir/workspaces/<id>/`. State lives in `$XDG_DATA_HOME/deskchoir/drafts.json` (normally `~/.local/share/deskchoir/drafts.json`). On first launch with old Alpha and Beta data, Deskchoir copies the old file to `drafts.json.v1` before saving in the new format.

## Runtime

The local controller sends the task and relevant observations to Ollama at `127.0.0.1:11434` using `qwen3:8b`. The model reads text extracted from screenshots and application state, including page selections, filenames or saved cells. It chooses among constrained actions. The launcher accepts a desktop ID from the catalog and takes no command line from the model. As with manual input, entering text into a terminal can run commands within the sandbox. Generated content can still be incorrect. The GUI verifies delivery and the application state, not factual accuracy.

Each job starts Hyprland under headless Sway inside Bubblewrap with a private network namespace, runtime directory, home and GPU render node access. A compatibility adapter requests xdg-shell 6 in the parent. Nothing loads into the host compositor. Cua and wtype operate on the private display. Draft mode uses the Cua background seat with terminal readback. See the [initial investigation](CUA-FINDINGS.md).

Chromium has a fresh profile and a local HTTPS tunnel restricted to public addresses for the exact hosts in the task or reply. It can send traffic to those hosts. The tunnel does not inspect HTTPS contents or limit HTTP methods. Use trusted public pages only. Only Files, Writer and Calc get a writable mount of their workspace folder. This experimental boundary shares the host kernel and GPU. Avoid untrusted documents and sensitive data.

## Build and verify

Tested on ARM64 Omarchy 4.6.1 with Hyprland 0.57.2. Requires the matching Hyprland headers and compiler, CMake, Ninja, pkg-config, Qt 6.8 or newer with Quick, Quick Controls, SVG, Wayland and Test, Git, pacman with Omarchy's cua-driver-bin package, curl, bsdtar, Bubblewrap, D-Bus, Sway with wlroots, Foot, Chromium, LibreOffice with GTK 3, Folio, socat, grim, wtype, wl-clipboard, Tesseract with English data, Python 3 with PyGObject and GIO, and libsecret. Local mode uses an Ollama server with qwen3:8b. The optional Mic button requires pw-record and Superwhisper. The default render device is `/dev/dri/renderD128`. Override with `DESKCHOIR_RENDER_NODE` if needed.

```sh
bin/prepare
bin/test
python tests/agent_test.py
python tests/cloud_test.py
python tests/voice_test.py
timeout 90 python tests/cloud_desktop.py
timeout 60 python tests/parallel.py
timeout 90 python tests/computer.py --online
cmake --install build --prefix ~/.local
```

`bin/prepare` fetches a pinned Cua revision, builds and tests the plugin, and extracts a repository-checksummed driver into the ignored `.runtime` directory. Run it again and reinstall after Hyprland or toolchain changes. It does not modify system packages. Omit `--online` to skip the public browser request. The computer test exercises desktop snapshots, app discovery, generic launching when Calculator is installed, a file move, saved Writer text, saved cells and joined input. The parallel test verifies overlapping text input and application readback across three isolated desktops without a model. The offscreen Qt tests exercise editing, selection, keyboard navigation, routing, persistence, pause and failed delivery.


## License

Deskchoir is available under the [MIT License](LICENSE). See [third-party notices](THIRD_PARTY.md) for the Omarchy starter code. The build fetches Cua separately and preserves its license in `.runtime/CUA-LICENSE.md`. System packages and hosted services have their own terms.
