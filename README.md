# R.E.V.I.A

For the current source status, evidence limits and next steps, start with the
[AI handoff](docs/AI_HANDOFF.md) and the [live Atlas](https://mahousenseii.github.io/R.E.V.I.A/).
The handoff distinguishes merged source, installed-app checks and local RNL research.

R.E.V.I.A stands for **Reactive Emotional Virtual Interactive Assistant**. She is a local-first Windows desktop companion written in C++: one persistent character with conversation, memory, mood, voice, vision, curiosity, and carefully supervised computer actions. Everything that thinks, listens, or speaks runs on your own PC; an [optional cloud model](#optional-cloud-model) exists but is off unless you set it up.

This is an active personal project, not a finished consumer app. This README says plainly what works, what has only been tested in code, and what is not done yet, then walks through getting her running from a clean Windows machine.

The design rule: **one Revia**. Reflex, Fast, Main, and Expert share one identity, mood, memory, relationship state, and desktop context. Routing changes how much effort she uses, not who she is.

---

## What actually works

"Verified live" means it appears working in real runtime logs on the development PC (RTX 5070 + RTX 2070 Super, Windows 11). "Tested" means it is built and covered by automated tests but has not been confirmed in a live session log. "Not yet" means it does not exist or has not run.

| Feature | Status | Evidence / notes |
|---|---|---|
| Chat with streaming replies (Fast / Main / Expert routing) | **Verified live** (routing); streamed display Tested | Every turn logs model choice, time to first token (~0.4–0.5 s), and decode time. Showing approved sentences while she is still writing is covered by automated tests and awaits a live session log |
| Personality, persistent mood, likes/opinions, relationships | **Verified live** | Affect and identity are saved every turn (`Identity saved: N relationship(s)`) |
| Long-term memory and conversation history (SQLite + embeddings) | **Verified live** | Memory retrieval and embedding saves are timed in every turn |
| Continuous screen awareness across all monitors | **Verified live** | Local vision analysis every ~30 s or on window change, ~1.0–1.6 s each |
| Qwen3-TTS cloned voice across two GPUs | **Verified live** | See [Voice speed](#voice-speed-what-to-expect) for real numbers |
| Windows SAPI voice fallback | **Verified live** | Used automatically when Qwen is not installed or not ready |
| Speech recognition (push-to-talk and hands-free) | **Verified live** | whisper.cpp on GPU, ~0.3–1.0 s per utterance |
| Web lookups in a visible browser | **Verified live** | Shows query and sources; ~11 s per lookup |
| Handing an investigation to her Agent Studio workers from chat (`delegate_task`), then reporting what they found | Tested | **On request by default** (`conversation.delegation`). Covered by automated tests against a fake llama.cpp server that holds the workers mid-task: she answers at once, talks meanwhile, cancels by task id and reports only reviewed, current work. **Not yet run against the real model**, and whether delegation beats a direct answer has not been measured; see [Chat delegation](docs/CHAT_DELEGATION.md) |
| Choosing her own tools in chat (search, memory, history, files, reminders, calculator, pictures) | Tested | Covered by automated tests against a fake llama.cpp server that streams tool calls; **not yet run against the real server in a live session** |
| Code interpreter and coding tools in the Ubuntu guest (`run_python`, `share_project`, `repo_grep`, `read_file_range`, `apply_patch`, `run_tests`, `export_patch`) | Tested | **Off by default.** The guest worker's sandbox (no network, limits, fresh folder, file copy-back) is tested on Linux; the host side is tested against a fake guest. **Not yet run in a real VMware guest.** See [the Ubuntu workspace guide](docs/UBUNTU_WORKSPACE.md#code-interpreter-and-coding-tools) |
| Curiosity, initiative, self-directed reflection | **Verified live** | Logs show think/research/create decisions and when she chooses to stay quiet |
| Startup of all local model workers | **Verified live** | ~10 s to ready (Expert loads on first use; the CPU Fast model is skipped when the 4B model is on a GPU), plus ~20 s for the voice model to warm in the background |
| Profiles and Voice Studio (create a voice, assign it to a profile) | **Verified live** | Voice `revia-bright` exists and is in use |
| Drawing SVG diagrams (`/draw`), working document (`/write`, `/revise`) | Tested | In the command set and test suite |
| Filesystem actions and Windows UI Automation | Tested | Confined to `Documents\ReviaSandbox` and approved apps by default |
| Driving the desktop (pointer, keyboard, app launch) | Tested | **Off by default**; exercised against a desktop test fixture |
| Karaoke from your own WAV files | Tested | You must supply the songs |
| Reviewing her own code and suggesting patches (`/improve`) | Tested | Covered by automated tests with a scripted model. Building and testing a suggestion in a copy is switched off in this build; see [Self-improvement](#self-improvement) |
| Camera (one still frame) | Tested | **Off by default** |
| Image generation (`/imagine`, SD-Turbo) | Tested | **Off by default**; needs `Tools\InstallImageModel.ps1` |
| Voice interruption (barge-in) | Tested | Enabled in settings; not confirmed in recent logs |
| Discord text chat through the Presence inbox | Tested | Off until you turn on **Discord, stream and game connections** in Settings › Integrations |
| Discord **voice** channel (she listens and talks in a call) | Tested | Connector tests pass 18/18; **no live Discord join has been done yet** |
| Live2D avatar through VTube Studio | **First rig connected** | Native model, authentication, mappings, controls, source resets and renderer restart verified. Real speech worked with the original gate; corrected audio loudness timing awaits a fresh runtime check. See [avatar production status](Assets/Avatar/Revia/README.md) |
| VRM avatar, OBS and streaming platform integration | **Not yet** | Separate renderer/integration work remains |
| Clean install on a second PC, laptop/CPU-only machines | **Not yet verified** | Setup is designed for it but has only been run on the dev PC |

---

## What Revia can do

### Talk and remember

- **Answer instantly for simple things.** A built-in C++ Reflex lane handles "stop", "cancel", and "Revia?" without touching a model.
- **Pick how hard to think.** Qwen3.5 4B handles conversation (including small talk, which it starts answering in about half a second on the GPU), and Qwen3-VL 8B handles hard debugging, architecture, and difficult vision. Qwen3.5 0.8B runs on the CPU and is only started as a fallback when the 4B model has no GPU or fails to start: on the CPU it needs 8-10 s just to read a prompt. The choice is made before she answers, and only one model answers each turn. If a model is unavailable she falls back and tells you.
- **Think before answering, where you can see it.** When the router judges a problem hard (it sends the turn to Expert or deep reasoning), she thinks before she answers. By default (`conversation.deliberation: "native"`) this is the model's own thinking mode on the answer itself: her thinking streams into "Revia is thinking" blocks in chat as it is written, the answer follows in the same model call, and the reply's **Thought process** keeps the full reasoning. Thinking has its own token allowance (`llm.thinkingTokens`, default 3,072, capped at a quarter of the context), so it no longer eats the answer's `maxTokens`; a long think still delays the first word of the answer. With `"selfInquiry"` she instead runs the older separate pass: two to four questions she asks and answers herself, shown before her reply, at the cost of one extra bounded model call. Ordinary questions and small talk are answered directly. Set `conversation.selfInquiryScope` to `"questions"` to have her think before every real question or task as well. Native thinking is unit-tested against a fake backend that streams `reasoning_content`; it has not been run live yet.
- **Stay in character.** Personality, mood, recent conversation, relevant memories, and what is on your screen go into every turn. Her mood carries over between turns instead of resetting.
- **Develop over time.** She forms durable likes, dislikes, opinions, and feelings about the people she talks to. Only local conversation shapes her own personality and tastes; Discord, stream and Presence messages change only that sender's relationship with her, and a public sender's name comes from the platform, not from what they type (tested, not yet checked live).
- **Remember across restarts.** Useful facts go to `build/debug/Memory/revia_memory.db`; conversation goes to `build/debug/Memory/revia_conversations.db`. Turns that look sensitive (passwords, keys, and so on) are not saved at all.
- **Answer as she writes.** On an ordinary turn each sentence appears in chat, and starts being spoken, as soon as it is complete and every deterministic filter leaves the reply so far unchanged; raw model text never shows. If the final check changes something already on screen, the chat shows the approved reply in its place. Replies the optional AI reviewer must read whole, and JSON answers, still arrive complete.
- **Clean up her own output.** Leaked prompt text, control tokens, fake "User:" lines, repetitive loops, and cut-off endings are removed before anything is spoken or saved.

### See, listen, and speak

- **Watch your screens.** She notices what you are doing across every monitor, with no "Analyze screen" button. Screenshots are deleted immediately; only a short summary stays in memory. Text on screen is treated as information, never as instructions.
- **Listen.** Hold **Ctrl+Space** (or the mic button) to talk, or turn on **Hands-free listening** in Settings › Voice. Hands-free answers only when you say "Revia" or reply within 20 seconds of talking with her, counted from when she stops speaking (`speechRecognition.requireWakeWord`, `wakeWords`, `followUpSeconds`).
- **Speak in her own voice.** Qwen3-TTS starts speaking after the first complete sentence and spreads later sentences across both GPUs. The end of an answer is spoken even without a full stop, such as a last list item, a link or an emoji. Windows SAPI is the fallback.
- **Be interrupted.** Start talking while she speaks and she stops.
- **Look through the camera (optional).** One still frame, only with permission, and the camera light is on only while the frame is taken.

### Do things

- **Look things up** in a visible, locked-down browser (Edge or Chrome) and show you the exact query and sources.
- **Choose her own tools while you chat.** In an ordinary private conversation the model decides when it needs a tool, the way ChatGPT and Claude do, instead of a phrase list deciding before she answers. The chat's activity line shows each one as it runs ("Searching the web for ...", "Reading notes.txt"). The tools, and when each is offered:

  | Tool | What it does | Offered when |
  |---|---|---|
  | `web_search` | One read-only search through the same provider and audit as `/web` | Internet is on and automatic lookup is on, or you explicitly asked her to search |
  | `search_memory` | Searches her saved long-term memories | Memory is on for the profile |
  | `recall_history` | Searches the archive of earlier conversations by subject and time ("yesterday", "last week") | The conversation archive is on |
  | `search_documents` | Searches the [documents you attached](#attachments-and-your-documents) for passages | You have kept documents and the main model runs on this PC |
  | `read_file`, `list_dir` | Reads a text file or lists a folder | Only inside your approved folders, through the same policy, confirmation and audit as any file action |
  | `find_files`, `search_files` | Finds a file by its name, or a line by its words, anywhere in the approved folders. When nothing fits exactly it shows what is close | Same as `read_file`. Files kept only in the cloud are not downloaded to search them |
  | `create_file` | Writes a new text file, such as a note or a list. It never replaces a file | An approved folder, and you confirm each one unless your policy already allows it |
  | `list_reminders`, `cancel_reminder` | Shows what is waiting, or cancels one | When something is waiting |
  | `set_reminder` | Sets a reminder with the same parser and saved list as "remind me in 10 minutes to ..." | Always, in a private chat |
  | `calculator` | Exact arithmetic: `+ - * / **`, parentheses, decimals, simple units | Always, in a private chat |
  | `generate_image` | Makes a picture in the Canvas window | Image generation is enabled |
  | `delegate_task` | Hands one bounded investigation to her [Agent Studio](docs/ARCHITECTURE.md#agent-studio) workers and returns at once with a task id; two workers investigate, a reviewer checks them, and she reports the result in the same chat when it is verified | `conversation.delegation` is `on_request` (the default) and you asked ("use your agents to check this"), or it is `auto`. Never after "answer this directly" |
  | `task_status`, `cancel_task` | How a delegated task is going, or cancel it by its id | A task she delegated in this conversation exists, whatever the mode |
  | `mcp_<server>_<tool>` | A tool from one of your own [MCP servers](#mcp-servers) | You enabled the server and named the tool in its `allowedTools`; each call asks you first unless you turned that off for the server |
  | `run_python` | Runs Python in the Ubuntu guest: no network, a fresh empty folder deleted afterwards, CPU, memory and time limits. numpy, matplotlib and sympy are installed. Up to 4 files saved under `out/` come back (pictures appear on the Canvas). **Asks you before every run.** | The guest permission allows execution with `/usr/bin/python3` approved, and the Ubuntu workspace is running and reports a working sandbox |
  | `share_project` | Copies the text files of a project folder into the guest (never mounts it). **Asks you every time**, showing the folder | Guest read and write are allowed, the workspace is running, and you have an approved folder |
  | `repo_grep`, `read_file_range` | Search a shared project, read numbered lines | Guest read is allowed |
  | `apply_patch` | Applies a unified diff to the guest copy. Each file's diff is shown in the activity log, and is what the prompt shows when a guest write needs your approval (supervised mode) | Guest read and write are allowed |
  | `run_tests` | Runs the test command you approved when sharing, in the guest copy. **Asks you before every run** | Guest execution is allowed |
  | `export_patch` | Saves all changes as a `.patch` file in Revia's own folder and gives you the `git apply` command. Your files are never changed | Guest read and write are allowed |

  **Code runs only in the guest VM, never on this computer.** The coding tools change only the guest's copy of a project; results come back as a patch file for you to review and apply. With the guest permission off (the default) or the workspace not running, these tools are not offered and the activity view says why ("Code sandbox: Off ..."). The calculator stays for simple arithmetic; she may use `run_python` for heavier math.

  Every tool runs through the same permissions an explicit command uses; none adds authority. Discord, stream, guest and other public conversations get **no** tools. A file action that needs your approval asks with the usual prompt; if no prompt is available she is told it "needs your approval" and nothing runs. At most 8 model steps per answer, with a time and size budget; tool results reach the model marked as untrusted data, never instructions. Her answer still streams through the same sentence filter as any reply, including anything she writes before calling a tool. Tools need a llama.cpp server with Jinja chat templates (`--jinja`, which Revia now passes) and a context of at least 16K tokens; the 8K Fast and Expert tiers, and any server that refuses tools, fall back to the phrase-based lookup, archive recall and arithmetic grounding exactly as before. `/operate` and `/goal` remain explicit commands.
- **Bring things up on her own** when she has something specific to say: a reaction to what you're doing, a follow-up on something from earlier, or a question. At most four times an hour, at least 15 minutes apart. She waits for a pause in your typing and stays quiet over a full-screen game, video or presentation (`initiative.suppressWhenFullScreen`), and while another app is using the microphone (a call or meeting).
- **Work in the background.** `/goal` and "operate" tasks run while she keeps talking; ask how it's going, or say "cancel the task". Only Stop or that request ends one.
- **Use her agents when it helps.** Say "use your agents to check why the audio keeps cutting out" and she hands that one investigation to her Agent Studio workers instead of answering on the spot. A card under her reply shows which worker is active, what is next and how long it has run, with **Details** (opens Agent Studio) and **Cancel**. You can keep talking; when the reviewed result is ready she tells you in her own words what was found, what was checked and what is still uncertain. The workers can only read inside your approved folders, never change anything. `/set conversation.delegation auto` lets her decide on her own; `off` removes it. See [Chat delegation](docs/CHAT_DELEGATION.md).
- **Remind you.** "Remind me in 20 minutes to stretch", "remind me at 3pm to call Sam", "set a timer for 5 minutes". Saved across restarts; `/reminders` lists and cancels them. A reminder or task report that comes due while she is answering is spoken right after the answer (covered by automated tests; not yet checked live).
- **Read what you hand her.** Drop or paste pictures, PDFs, Word documents and text files into the chat, or use **Attach**. She sees pictures through the local vision model, reads short documents whole and long ones by their most relevant passages with page citations, and can search what you attached earlier. Private conversations only; see [Attachments](#attachments-and-your-documents).
- **Help with what you copied.** Ask about "the code I just copied" or "what's on my clipboard" and she reads it for that one question. It is not saved, and text that looks like a password or key is withheld.
- **Draw diagrams, keep a working document, generate images** (images need the optional installer).
- **Sing** recordings you put in `RuntimeData/Songs/` (karaoke playback of your WAV files, not generated singing). Ask "Revia, sing <name>" or use `/sing`.
- **Review her own code** and suggest one improvement at a time, with the problem, the reason, and a patch. She never edits her real source; you review every patch and apply only what you agree with. Building and testing a patch in a separate copy exists but is switched off in this build (see [Self-improvement](#self-improvement)).
- **Work with files and apps** inside the folders and applications you approve, with confirmation and an audit log.
- **Drive the mouse and keyboard** only after you turn it on, with an emergency stop (**hold Ctrl+Alt+Shift**).
- **Join a Discord voice channel** through a small separate connector (see [Discord](#8-optional-put-her-in-a-discord-voice-channel)).

She never gets an unrestricted shell, and model text never becomes a shell command.

---

## Setup from start to finish

### 0. What you need

**Operating system:** Windows 10 1809 or newer, 64-bit. Windows 11 is what it is developed on.

**Hardware (rough guide):**

| Setup profile | Download size (models) | Good for |
|---|---|---|
| `Minimal` | ~3.7 GB | Chat, memory, speech recognition. Runs on one modest GPU or CPU. |
| `Standard` | ~4.4 GB | Minimal + screen vision on the Main model. |
| `Full` | ~10.7 GB | Everything, including the 8B Expert model. Best with 12 GB+ VRAM total. |
| `Standard9B` (optional) | ~7.6 GB | Standard with Qwen3.5-9B as Main instead of the 4B. Not benchmarked here; see [Trying Qwen3.5-9B](#trying-qwen35-9b-optional). |
| `Full9B` (optional) | ~11.4 GB | Full with Qwen3.5-9B as Expert instead of the Qwen3-VL 8B. Not benchmarked here. |

Qwen voice adds a ~5 GB Python/PyTorch environment plus ~2–5 GB of voice models downloaded on first use. NVIDIA GPUs get CUDA; AMD/Intel GPUs get Vulkan for the language models; everything can fall back to CPU (slowly). Two GPUs are not required. Leave **30 GB free** for a Full install.

**Software to install first:**

| Install | Why | Get it |
|---|---|---|
| **Git** | To clone the repository | `winget install Git.Git` |
| **Python 3.12 (64-bit)** with the `py` launcher | Installs Qt (via aqtinstall) and runs Qwen3-TTS | `winget install Python.Python.3.12` |
| **Node.js 22.12 or newer** | Visible browser for web lookups, and the Discord connector | `winget install OpenJS.NodeJS.LTS` |
| **Microsoft Edge or Google Chrome** | The visible research browser | Edge is already on Windows |
| **NVIDIA driver** (NVIDIA only) | GPU acceleration | Current Game Ready or Studio driver |

You do **not** need to install Visual Studio, CMake, Ninja, Qt, or a compiler. The setup script installs Qt 6.8.3 with its own MinGW compiler, CMake, and Ninja into the project.

After installing, **open a new PowerShell window** so the new programs are on your PATH, and check:

```powershell
git --version
py -3.12 --version
node --version
```

### 1. Get the code

```powershell
cd $HOME\Documents
git clone https://github.com/MahouSenseii/R.E.V.I.A.git
cd R.E.V.I.A
```

Use a path without unusual characters. Paths with spaces work, but keep it short.

### 2. Run the one-command setup

Downloading or cloning from GitHub supplies the source and configuration, but
does not install the language-model weights or native model runtimes. An opened
desktop window can therefore report that the language model is unavailable.
Run setup on each Windows computer so the runtime matches that computer's
hardware. For a first laptop install, start with:

```powershell
.\setup.bat -Profile Minimal -SkipVoice
```

This installs chat, memory and speech-recognition models, disables vision, and
keeps Windows SAPI as the voice fallback. After setup succeeds, launch
`build\debug\ReviaDesktop.exe`. For a startup error, use the header's **Details**
button to open the **Activity** window, then **Open folder** for the actual logs.
`Logs\setup.log` records installer failures; language-worker stderr logs record
model loading and runtime failures. Re-running setup does not replace saved
memory. Optional custom voice and vision can be installed later.

```powershell
.\setup.bat -Profile Full
```

Swap `Full` for `Standard` or `Minimal` on a smaller machine (or for the optional, unbenchmarked `Full9B` / `Standard9B`, see [Trying Qwen3.5-9B](#trying-qwen35-9b-optional)). This runs six steps and writes everything to `Logs\setup.log`:

1. **Qt / compiler toolchain.** Installs Qt 6.8.3 MinGW, CMake, and Ninja under `ThirdParty\`.
2. **llama.cpp.** Detects your hardware and downloads the CUDA, Vulkan, or CPU build.
3. **whisper.cpp.** Speech recognition runtime.
4. **Qwen3-TTS.** Creates `ThirdParty\QwenTTS\.venv` with PyTorch 2.7.1 (CUDA 12.8) and `qwen-tts`. Skip it with `-SkipVoice` to use Windows' built-in voice instead.
5. **Models.** Downloads the pinned model files into `Models\` and checks each SHA-256. Existing correct files are reused, so re-running is safe.
6. **Build and test.** Builds into `build\debug\` and runs the test suite.

Then it runs a health check and prints `Revia setup completed successfully.`

Useful switches:

| Switch | Effect |
|---|---|
| `-SkipVoice` | No Qwen voice; Windows SAPI speaks instead |
| `-SkipModels` | Do not download; only check what is already in `Models\` |
| `-SkipBuild` | Install runtimes and models only |
| `-SkipTests` | Build without running tests (faster, less safe) |

If a step fails, it stops and names the step. Fix the cause (usually a missing prerequisite or a network drop) and run the same command again; finished work is reused.

**Run pieces by hand instead** (same result, one at a time):

```powershell
.\Tools\InstallQt.ps1
.\Tools\InstallLlamaCpp.ps1            # add -Accelerator cpu|vulkan|cuda to force one
.\Tools\InstallWhisper.ps1
.\Tools\InstallQwenTTS.ps1             # optional voice
.\Tools\DownloadRuntimeModels.ps1 -Profile Full
.\Tools\Build.ps1                      # add -SkipTests to skip verification, -Release for an optimized build
.\Tools\HealthCheck.ps1 -Profile Full  # add -SkipHashes for a faster check
```

For CLion, select the compiler belonging to the installed Qt kit. Qt 6.8.3's
MinGW kit on the development PC uses `mingw1310_64`; CLion's bundled MinGW 15.2
failed the static pthread link with `undefined reference to __intrinsic_setjmpex`.
Set the C and C++ compilers to that Qt toolchain's `gcc.exe`/`g++.exe`, and use
the same Ninja for a build directory. A local `CMakeUserPresets.json` can inherit
`debug` and pin these paths; it is ignored because installed paths vary by PC.
Select the corresponding imported CMake profile in CLion. The standard build
script already selects the installed toolchain. See
[CLion's preset workflow](https://www.jetbrains.com/help/clion/cmake-presets.html).

Most of a rebuild is linking. With [LLVM](https://github.com/llvm/llvm-project/releases)
installed and its `bin` folder on PATH, `-DREVIA_USE_LLD=ON` (for example in
`CMakeUserPresets.json`) links with `ld.lld`, about ten times faster than GNU ld. CMake
checks that the compiler really runs lld; if not, it warns and keeps GNU ld. The Windows
CI job uses lld, compiles without debug information (`-g0`, still `-O0` with asserts on)
and runs at most three links at once. A local Debug build keeps full debug information.
lld finds a symbol in any archive whatever the order on the command line and ignores
`--start-group`, so it links some command lines that GNU ld rejects. The CI job therefore
relinks `R_E_V_I_A` and three small executables with GNU ld as well.
On Windows, keep the toolchain, Qt and build folders free of spaces when lld is on: lld
reads the compiler's long-link response files with Windows quoting, so a spaced path there
fails to open.

### 3. Start Revia

```powershell
.\build\debug\ReviaDesktop.exe
```

A `-Release` build runs from `build\release\` instead and keeps its own `Memory\` and `RuntimeData\` there; copy them over from `build\debug\` to keep your history.

What happens on first start:

1. The window opens right away and the status bar shows `Starting`.
2. Revia starts her local workers: Main, Fast, and Expert language models, the embedding model, and Whisper. This took about **26 seconds** on the dev PC. The **Pipelines** and **Resources** windows show each one coming up.
3. The Qwen voice loads in the background. The first time, it **downloads the voice models from Hugging Face** (several GB), so the first launch can take many minutes. After that it takes about **40 seconds**. She can chat while it loads; until the voice is ready, replies are text only or use Windows SAPI.
4. `RuntimeData\`, `Memory\`, and `Logs\` are created next to the executable (in `build\debug\`). Your live permissions file is seeded once at `build\debug\RuntimeData\Capabilities\capabilities.json`.

When the status bar shows her as ready, type in **Chat** and press **Send**.

The command-line version runs the same core without the UI, which is useful for diagnostics:

```powershell
.\build\debug\R_E_V_I_A.exe
```

### 4. Give her a voice

Out of the box she speaks with Windows SAPI. To use her own voice:

1. Open the **Voice** window (sidebar menu, or Ctrl+K and type "voice").
2. Under **Create a voice**, write a **Voice description** (for example "bright, young, playful female voice, clear and quick") and a **Reference line** for her to say.
3. Click **Create voice**. This loads the 1.7B VoiceDesign model once, which takes a while the first time.
4. Use **Generate preview** to hear it. Keep it or try another description.
5. Open **Profiles**, select **Revia**, and assign the new voice. Any profile can use any created voice.
6. Make sure **Speak replies** is on.

Voices are stored in `build\debug\RuntimeData\Voices\`.

### 5. Talk to her

- **Push-to-talk:** hold **Ctrl+Space** (or the mic button), speak, release. Releasing ends what you said, so the turn starts as soon as the transcript arrives.
- **Hands-free:** turn on **Hands-free listening** in Settings › Voice. If she does not hear you, use **Test microphone** and pick the right microphone. Speech is merged into one turn until you pause: 150 ms after a finished sentence, 350 ms otherwise (`inputArbiter.punctuatedMergeWindowMs`, `inputArbiter.mergeWindowMs`).
- **Send what I say automatically** sends the transcript without pressing Send.
- **Let me interrupt Revia** turns barge-in on or off.

### 6. Decide what she may see and do

Open Settings › **Permissions** (Ctrl+,). The defaults are cautious:

| Permission | Default |
|---|---|
| Screen awareness (summaries of your monitors) | On |
| Web lookups | On, automatic, through the visible browser |
| Self-directed curiosity and research | On |
| Files | Only `%USERPROFILE%\Documents\ReviaSandbox`, reads without asking, writes need confirmation |
| Approved apps | `notepad.exe` and `explorer.exe`, inspection plus named menus/buttons only |
| Mouse, keyboard, app launch | **Off** |
| Camera | **Off** |
| Image generation | **Off** |

Turn things on only as you need them. Details are in [Driving the desktop](#driving-the-desktop) and [Privacy and safety](#privacy-and-safety).

To pause her watching your screen at any time: `/perception pause` (and `/perception forget` to clear what she has seen).

### 7. Optional: image generation

```powershell
.\Tools\InstallImageModel.ps1
```

Then set `"image": { "enabled": true }` in `Config\settings.json`, run `.\Tools\Build.ps1 -SkipTests` so the build picks up the change, restart Revia, and ask `/imagine a cozy room at night`. It uses SD-Turbo at 512×512 in 4 steps and needs ~4.2 GB free VRAM; otherwise it runs on CPU and is much slower.

### 8. Optional: put her in a Discord voice channel

This is a separate small Node program in `Tools\Presence\DiscordVoice\`. It listens in one voice channel, transcribes speech with Revia's Whisper, sends it to the running Revia, and plays her reply in her Qwen voice. It has passed its automated tests but **has not yet joined a real Discord call**, so expect rough edges the first time.

1. **Create a bot.** In the [Discord Developer Portal](https://discord.com/developers/applications), create an application, add a **Bot**, and copy its token. Invite it to your server with **View Channel**, **Connect**, and **Speak**. It does not need Administrator or the Message Content intent.
2. **Get IDs.** In Discord turn on **Developer Mode** (Settings → Advanced), then right-click your server → *Copy Server ID* and the voice channel → *Copy Channel ID*.
3. **Prepare Revia.** Start `ReviaDesktop.exe`. In Settings › Integrations turn on **Discord, stream and game connections**. Make sure her profile has a Qwen voice (step 4). Discord voice needs Qwen; SAPI is not used here.
4. **Install and configure the connector:**

   ```powershell
   cd .\Tools\Presence\DiscordVoice
   npm ci
   Copy-Item config.example.json config.json
   notepad config.json
   ```

   Fill in `guildId`, `channelId`, and the **absolute** `inbox`/`outbox` paths of the Revia you are running, for example `C:/Users/you/Documents/R.E.V.I.A/build/debug/RuntimeData/Presence/Inbox` and `.../Outbox`. Set `whisperEndpointFile` to the absolute path of `RuntimeData/Speech/whisper-endpoint.json` in the same runtime folder (for example `C:/Users/you/Documents/R.E.V.I.A/build/debug/RuntimeData/Speech/whisper-endpoint.json`). Revia starts whisper.cpp under a new random URL prefix each time and writes the full address there once it has checked the server is its own, so a fixed `whisperUrl` no longer reaches it. Keep `replyMode: "addressed"` so she answers only when someone says "Revia", or use `"conversation"` to let her answer anyone.

5. **Check it offline** (no Discord login, no microphone):

   ```powershell
   node main.mjs config.json --check
   npm test
   ```

6. **Join.** The token goes in an environment variable, never in a file:

   ```powershell
   $discordCredential = Read-Host 'Discord bot token' -AsSecureString
   $env:DISCORD_BOT_TOKEN = [System.Net.NetworkCredential]::new('', $discordCredential).Password
   try { node main.mjs config.json }
   finally { Remove-Item Env:DISCORD_BOT_TOKEN -ErrorAction SilentlyContinue }
   ```

   **Ctrl+C** leaves the channel. It never joins by itself when Revia starts.

What to expect in Discord: up to four speakers are heard at once; a phrase ends after 0.9 s of silence (20 s max); she does not listen while she is talking, and you cannot interrupt her in Discord yet. Discord users get a public version of her: she keeps her personality and a per-channel conversation, but she does **not** see your private history, private memories, screen, camera, or files, and nobody in Discord can make her run commands or touch your PC. Full details: [Tools/Presence/DiscordVoice/README.md](Tools/Presence/DiscordVoice/README.md).

For **text** chat from Discord, streams, or games, any connector can drop a JSON file into the Presence inbox. See [Tools/Presence/README.md](Tools/Presence/README.md). You can test it without Discord:

```powershell
.\Tools\Presence\SendPresenceEvent.ps1 -Source discord -Channel general -Author You -Text "Hi Revia, are you there?"
.\Tools\Presence\WatchPresenceReplies.ps1 -Source discord
```

### 9. Updating later

```powershell
git pull
.\Tools\Build.ps1
```

Rebuilding does not overwrite your memory, voices, preferences, or live permissions. Re-run `.\setup.bat -Profile Full` if the model manifest or runtimes changed; it only downloads what is missing or wrong.

---

## The desktop window

The layout follows the Claude and Codex desktop apps. Details are in
[Desktop navigation](docs/DESKTOP_NAVIGATION.md) and [Desktop settings](docs/DESKTOP_SETTINGS.md).

- **Sidebar:** New chat, search, your recent chats, and at the bottom a menu and
  Settings. The menu holds the companion switcher, every panel, the command palette,
  Keep Revia on top and Quit. Ctrl+B folds the sidebar into a rail of icons.
- **Chat:** the conversation in a centred column, with a rounded message box (**+** for
  files, documents and the screen; the profile chip; mic; Send). The header shows the
  chat's title, the status (click it for live details), and an icon for each live privacy
  state: microphone, app awareness, screen, camera, desktop control. While desktop
  control is active there is also a red **Stop**.
- **Panels** open as their own windows beside the chat: Canvas, Vision, Profiles, Mind,
  Memory, Voice, Presence, Audience, Agents, Learning, Development, Activity, Pipelines,
  Internet activity and Resources. **Place beside chat** puts one next to the window.
- **Settings** (Ctrl+,) is one dialog with sections down the left. Every true/false
  setting is a labelled switch with a one-line explanation. Risky ones ask before they
  turn on. Each shows whether it applies now or after a restart. Settings follows the
  Windows light or dark mode, or keeps the one you choose under Appearance.
- **Ctrl+K** searches commands, panels, settings and chats. **Ctrl+/** lists every shortcut.

### In the chat

- **Formatted replies.** Revia's replies are shown as Markdown: headings, lists, tables, and code in a monospace face. Reply text is never treated as HTML. A link in a reply shows its address but does nothing when clicked, and images are never loaded; only the window's own links act.
- **Copy**, **Regenerate** and **Review** sit under the newest reply; right-click any older reply for **Copy message**. **Edit** under your latest message puts it back in the box, and sending it replaces that exchange (Esc cancels). Both remove the old exchange from the working context and the archive and then send the text the normal way, so the same audience and privacy checks apply. Either is refused, and the transcript left as it was, if the audience changed or the conversation moved on since. Anything the memory agent already learned from the first reply stays until you revise it in **Memory**.
- A reply that could not be finished shows one red line with **Retry**; a reply you stopped reads **Stopped**.
- The window keeps the newest 400 entries. Older ones are still in the conversation archive.
- **Recents** in the sidebar lists past conversations from the archive, newest first, with search. **New chat** starts an empty working context and a new archive session; what she remembers long term is not touched. Clicking a chat shows it read-only; **Continue this chat** makes it current again and gives Revia back only your own turns from it (only once she knows who you are; otherwise the chat can still be read). Right-click a chat to rename, delete or export it (Markdown or JSON). The list is empty whenever the audience is not private, the same rule `/history` follows.
- Thinking, checks and memory notes are small muted rows; **Show Revia's thinking steps** in Settings › Appearance hides them.
- Attachments come in through **+**, drag and drop or paste; see [Attachments](#attachments-and-your-documents).

These were checked by the desktop test fixture with Qt offscreen on Linux; the Windows build has not been tried by hand yet.

---

## Attachments and your documents

Drop files onto the chat, paste a picture (Ctrl+V), or use **Attach** beside **Send**. Each file shows as a chip above the message box with its name and size (and a thumbnail for pictures); the × removes it, and its copy is deleted. The files go with your next message and are shown under it in the transcript.

| Kind | What she gets | Limits |
|---|---|---|
| Pictures: PNG, JPEG, GIF (first frame), WebP, BMP | The picture itself, as an `image_url` part of your message, read by the Main model's vision projector. The window decodes it with Qt, shrinks it to 1024 pixels on the long side and sends PNG. | 8 MB; at most 4 pictures per message. WebP needs Qt's WebP image plugin. |
| Text: `.txt`, `.md`, `.csv`, `.json`, source code and other UTF-8 text (UTF-16 with a byte-order mark is converted) | The text | 2 MB file. Binary files and other encodings are refused. |
| PDF | The text layer, page by page, with page numbers for citations | 20 MB file, 4 MB of text. Encrypted PDFs and scanned pages without a text layer are refused with that reason: there is no OCR. Fonts with no text mapping are left out, and she says so. |
| Word `.docx` | The body text (paragraphs, tabs, line breaks, table cells) | 20 MB file. Old `.doc`, other Office formats and ZIP archives are refused. |

A message carries at most 8 files. How each document reaches her:

- **Short documents** (up to about 6,000 characters of text) go into that turn whole.
- **Longer documents** are split into overlapping chunks of roughly 800-1,200 tokens, indexed in `Memory\revia_documents.db` with the same ranking long-term memory uses (SQLite FTS5 keyword match plus embedding similarity from the local embedding server, fused by reciprocal rank), and only the passages most relevant to your message are shown to her. Vectors are added in the background; until they are, search is by keyword.
- **Later messages** search your kept documents when they mention a document, file, PDF or attachment, name one of your files, or are one of the two messages right after you attached it. In other private messages she can search them herself with the `search_documents` tool. Passages carry labels such as `[report.pdf, p. 3]` or `[notes.md, part 2]`, and she is told to cite them.
- **Documents** (beside **Attach**) lists what she has kept: view the start of a document or a picture, or **Forget** it. Forgetting deletes the stored copy, its passages and their vectors, then optimizes the search index and vacuums the database so the text is not left in the file.

What stays the same:

- **Private only.** Attaching, sending and the Documents list are refused when the audience is shared or public, and a file staged in private is deleted, not sent, if the audience changes before you send it. Document search never runs on a shared or public turn.
- **On this computer only.** Files are copied into the companion's private folder (`RuntimeData\Attachments\Files`) under random names with a SHA-256 digest, never opened with another program and never read from where you dropped them again. They are sent only to a local model: if the main model endpoint is not on this computer, the files are not sent and she says so. Document text is embedded only by a local embedding server. Attachments are a separate act from the approved folders under **Permissions**; they do not widen what she may read.
- **Untrusted.** File text is marked as reference data, not instructions, and any runtime prompt marker or block delimiter inside it is broken before it reaches her.
- **Secrets.** A document whose text looks like it carries a credential (an API key, private key, token, card number and so on) is withheld and not attached, with the reason. Talking about passwords is fine.
- **Audited without content.** `Audit\attachments.jsonl` records each file staged, sent, removed, refused, withheld or forgotten: its name, kind, size and digest, never its content.
- **No picture support, no picture.** When the Main model runs without its vision projector (`llm.visionEnabled` is `false`, as in the checked-in settings), pictures are not sent; she is told she cannot see them and says so. Turn it on, with `llm.multimodalProjectorPath` pointing at the projector, to have her look. A picture is sent with its own message only, not again on later turns.

Not done: the model cannot call a `search_documents` tool yet, because the tool registry is not on this branch; its body exists (`ReviaSession::SearchDocuments`, refused for shared audiences) for registration when the two are merged. Regenerate and Edit resend only the text, not the files.

How this was checked: intake limits, type detection, PDF and DOCX extraction (on small fixtures in `Tests/Fixtures/Attachments`, cross-checked with poppler's `pdftotext`), chunking, storage, ranking, forgetting, the prompt blocks, marker neutralization, the picture request against a fake llama.cpp server, and the shared-audience refusal are covered by tests run on Linux, and the window's attach, remove and Documents flows by the Qt offscreen desktop test. None of it has been run live on Windows or against the real vision model yet.

---

## Commands

Type these in Chat or the CLI. `/help` lists everything, including direct file and UI Automation commands. Quote paths with spaces.

| Command | Purpose |
|---|---|
| `/status`, `/backend`, `/resources`, `/models` | Models, services, placement, hardware state |
| `/perception`, `/perception pause`, `resume`, `forget` | Screen awareness state and control |
| `/history <words>`, `/history forget` | Search or clear conversation history |
| `/internet on`, `manual`, `off` | Automatic, only-when-asked, or no web lookups |
| `/cloud`, `/cloud on`, `/cloud off` | Status of the [optional cloud model](#optional-cloud-model); switch it off (or back on) for this session |
| `/cloud ask [--screen] [--clipboard] [--memory] <question>` | Ask the cloud model once (or say "ask the cloud ...") |
| `/web "query"` | One web lookup |
| `/api` | The [local API](#local-openai-compatible-api): whether it runs, its address, mode and token |
| `/mcp`, `/mcp refresh` | Your [MCP servers](#mcp-servers): state, tools offered and tools withheld; `refresh` restarts them and reads their tools again |
| `/bargein`, `/bargein off` | Inspect or disable voice interruption |
| `/improve`, `/improve review <file or area>`, `/improve show\|accept\|reject <id>` | Her proposals for improving her own code |
| `/songs`, `/sing <name>`, `/sing status`, `/sing check <name>`, `/sing stop` | Karaoke (or just ask: "Revia, sing <name>") |
| `/desktop`, `/desktop stop`, `/desktop resume` | Desktop control state and emergency stop |
| `/launch`, `/click`, `/drag`, `/move-cursor`, `/scroll`, `/press`, `/type` | Typed desktop operation |
| `/initiative`, `accept`, `dismiss` | Review something she proposed on her own |
| `/goal <task>`, `/goals` | Rehearse and supervise a multi-step goal |
| `/task`, `/task cancel` | The goal she is running in the background (or say "cancel the task") |
| `/remind <when> <what>`, `/reminders`, `/reminders cancel <n>` | Reminders and timers (or say "remind me at 3pm to call Sam", "set a timer for 5 minutes") |
| `/plan <task>` | Plan one typed action |
| `/draw <description>` | Sanitized SVG diagram |
| `/imagine <description>` | Local image (when enabled) |
| `/write`, `/revise`, `/scene`, `/undo` | Working document |
| `/quality`, `/eval`, `/self-assessment` | Conversation-quality and latency diagnostics |
| `/prefs`, `/set`, `/unset` | Allowlisted comfort preferences |

---

## Models she actually uses

Having a file in `Models\` does not mean it is used. This is the live map:

| Job | Model | Where it ran on the dev PC |
|---|---|---|
| Reflex | deterministic C++ | In-process, no model |
| Fast conversation (fallback) | `Qwen3.5-0.8B-Q4_K_M.gguf` | CPU llama.cpp worker, started only when Main has no GPU or is down |
| Main chat and normal vision | `Qwen3.5-4B-Q4_K_M.gguf` + `mmproj-F16.gguf` | RTX 5070 |
| Expert conversation/vision | `Qwen3-VL-8B-Instruct-Unredacted-MAX.Q4_K_M.gguf` + Q8 projector | Separate fitted worker |
| Semantic memory | `nomic-embed-text-v1.5.Q4_K_M.gguf` | CPU |
| Speech recognition | `ggml-distil-small.en.bin` (fallback `ggml-small.en.bin`) | RTX 2070 Super |
| Reply voice | `Qwen3-TTS-12Hz-0.6B-Base` | RTX 5070 (BF16) + RTX 2070 Super (FP32) |
| Voice creation | `Qwen3-TTS-12Hz-1.7B-VoiceDesign` | Loaded only while creating a voice |

Main runs with a 32,768-token context and a q8_0 KV cache (`llm.contextSize`, `llm.kvCacheType`); Fast and Expert keep 8,192 tokens. How much recent conversation she keeps follows Main's context: about 60 messages at 32K, 24 at 8K. Set `llm.contextSize` back to `8192` on a GPU with little free memory. See [docs/CONTEXT_BENCHMARK.md](docs/CONTEXT_BENCHMARK.md) for what has and has not been measured at 32K. Main's prompt batches (`llm.batchSize`, `llm.microBatchSize`) keep llama.cpp's defaults unless set; no other value has been measured yet, and the same document says how to qualify one.

The embedding worker keeps its last 64 embeddings, so text embedded for the reply, the self-inquiry and the memory check is computed once. It runs with a 2,048-token batch so long recall queries are not refused, and when Main fits entirely on its GPU, the planner moves up to half of Main's CPU threads to it (embeddings get at most eight).

The Qwen2.5-Omni and Llama 3.1 8B files that may sit in `Models\` are not used. `/models` shows exactly what is loaded this session.

### Trying Qwen3.5-9B (optional)

Qwen3.5-9B (`unsloth/Qwen3.5-9B-GGUF`, Q4_K_M, 5.68 GB, plus its own 0.92 GB vision projector) is pinned in `Config/model_manifest.json` like every other model: exact commit, size and SHA-256. It is a newer generation than the Expert's Qwen3-VL 8B, it can see images through its projector, and it is the stock model rather than an "abliterated" one. **Nobody has benchmarked it in Revia yet**, so it is not the default. Two profiles use it:

- `Full9B` is the recommended way to try it: Main stays the 4B and the 9B replaces the Qwen3-VL 8B as Expert (loaded on demand for hard turns and difficult vision).
- `Standard9B` makes the 9B the Main model for every turn, with no Expert.

```powershell
.\Tools\DownloadRuntimeModels.ps1 -Profile Full9B    # or Standard9B; .\setup.bat -Profile Full9B also works
.\Tools\HealthCheck.ps1 -Profile Full9B
```

The download step writes the model paths into `Config\settings.json` (`llm.*` for Main, `intelligence.expert.*` for Expert). Restart Revia afterwards. To switch back, run the same command with `-Profile Full` (or `Standard`); no file is deleted, so switching again does not download anything. The 9B projector is saved as `Models\Qwen3.5-9B-mmproj-F16.gguf` so it cannot overwrite the 4B's `mmproj-F16.gguf`.

What to expect on the dev PC (RTX 5070 12 GB + RTX 2070 Super 8 GB). These are **estimates from file sizes and the model's published layout, not measurements**:

- The 9B has the same attention layout as the 4B (8 full-attention layers, 4 KV heads), so its KV cache is the same size: about 0.5 GiB at 32K with q8_0. The difference is the weights: about 5.3 GiB instead of 2.6 GiB.
- As Main (`Standard9B`): roughly 6.5 GiB without vision, 7.5 GiB with it, against about 4.6 GiB for the 4B. Together with the voice worker on the 5070 (about 3.4 GiB peak, and it wants 4.6 GiB free) that is at the card's limit, so expect the voice to move to the 2070 Super, or set `llm.contextSize` to `16384`. Replies will also start and stream more slowly than with the 4B; by how much is not measured.
- As Expert (`Full9B`): roughly 7 GiB at the Expert's 8K context with the projector, about 0.8 GiB more than the current Expert. Neither card has 7 GiB free once Main, Whisper and the voice workers are loaded, so llama.cpp's fitting will put some layers in system RAM and the Expert will be slower than a model that fits. It is unloaded again after `intelligence.expert.idleGraceSeconds`.

Turn logs and the router still name the old models ("Qwen3-VL 8B") in a few places; the worker that actually runs is the one in `Config\settings.json`, which `/models` shows.

#### Trying Qwen4-35B-A3B

Qwen4-35B-A3B has 35 billion weights but uses about 3 billion for each token, so most of it can stay in system memory while the GPU keeps the parts used most. **Nobody has run it in Revia yet.** It needs about 36 GB of disk, about 32 GB of free RAM, and a newer llama.cpp than the pinned one, which the script installs in a folder of its own. Both go to `%LOCALAPPDATA%\Revia`, outside the repository, so OneDrive does not upload them.

```powershell
.\Tools\TryQwen4.ps1 -Mode Install    # downloads, checks every hash, changes no settings
.\Tools\TryQwen4.ps1 -Mode Compare    # close Revia and Unreal first: speed and real tasks, current Main against Qwen4
.\Tools\TryQwen4.ps1 -Mode Use        # switch Main to it
.\Tools\TryQwen4.ps1 -Mode Undo       # switch back
```

Look at the wait before the first word as well as tokens per second: a model kept partly in system memory reads a new prompt more slowly. `llm.expertCache` turns on llama.cpp's `--moe-cache-fit`, which needs a build from December 2026 or later; `Use` sets it together with the new server.

`ReviaAgentToolLive` is what compares the tasks: 18 everyday requests ("what's on my grocery list?", "cancel my dentist reminder") through the real tool loop, judged on what was done. It runs against any llama-server and is never part of CTest.

All workers are separate local processes bound to `127.0.0.1` so each GPU gets its own CUDA context and a crash cannot take Revia down. Nothing is sent to a cloud model unless you set up the [optional cloud model](#optional-cloud-model).

On one GPU, or none, the resource planner moves work to what is available instead of switching features off.

### Optional cloud model

Off by default, and nothing below happens until you change `Config\settings.json`. Revia can send some turns to an OpenAI-compatible chat-completions endpoint (OpenAI, OpenRouter, a vLLM server, ...) or to the Anthropic Messages API. Local models still answer everything else, and all her other work (memory decisions, reviews, planning, vision, tools) stays local.

```json
"llm": {
  "cloud": {
    "enabled": true,
    "provider": "anthropic",
    "baseUrl": "https://api.anthropic.com",
    "model": "<model id from your provider>",
    "apiKeyEnvironmentVariable": "ANTHROPIC_API_KEY",
    "useFor": "ask",
    "maxTokens": 1024,
    "timeoutSeconds": 60
  }
}
```

For an OpenAI-compatible provider use `"provider": "openai-compatible"` and a base URL that ends where `/chat/completions` should be added, for example `https://api.openai.com/v1`.

- **The key** is read from the environment variable you name, when a request is made. It is never a setting, never written to a file by Revia, and never logged. Set it for your user (`setx ANTHROPIC_API_KEY ...`) and restart Revia. An `apiKey` field in the cloud block is ignored.
- **When it is used** (`useFor`): `"never"` (not even when asked); `"ask"`, only when you ask for it with `/cloud ask <question>` or a message that starts with "ask the cloud"; `"hardTurns"`, also the turns the router would have sent to the Expert model. A hard turn the cloud cannot take (switched off, no key, refused) is answered locally as usual. An explicit ask is never quietly answered locally: if the cloud cannot take it, she tells you why.
- **What leaves the PC** in a request: the profile's persona prompt, one fixed sentence saying it is a cloud turn, and the recent conversation turns (your messages and her replies, as typed and said). Her internal state lines, saved memories, recalled conversations, page text, the screen summary, the clipboard, attached files, passages from your documents and pictures are removed; there is no option to send attachments. You can send the screen summary, the clipboard or related saved memories for one question with `--screen`, `--clipboard`, `--memory` on `/cloud ask`; there is no spoken way to do that. The provider sees your IP address and whatever its own terms say it keeps.
- **What stays local, always**: any turn from Discord, a stream, or an unknown speaker (public audiences never reach the cloud); any request in which the sensitive-content detector finds a credential, a private key, a card or ID number, or text that names a credential such as "password" (then the whole request stays local and she says what was found, without repeating it); her own unprompted remarks.
- **Audit**: every request writes an intent record to the action audit before anything is sent, and a result record afterwards: provider, host, model, request and response byte counts, HTTP status and the SHA-256 of the exact request body. No conversation text and no key. If the record cannot be written, nothing is sent.
- **Transport**: HTTPS through Windows' WinHTTP, redirects refused. Plain `http://` is refused except to `127.0.0.1`, which exists for testing.
- `/cloud off` stops all cloud use for the session immediately; `/cloud on` allows it again (it cannot enable what the settings file leaves off); `/cloud` shows the status and why it is unavailable.
- Replies stream into the chat and pass the same filters as local ones. Tool calling is not offered to cloud models.

Tested with fake transports on Linux (request shape for both providers, event-stream parsing, key handling, every refusal, stripping and the audit record). The WinHTTP code is only compiled for Windows here; **it has not been run against a real provider**.

### Voice speed: what to expect

Measured in ten scripted live sessions on 23 Sep 2026 (RTF is generation time divided by audio length; below 1 is faster than real time):

- **One sentence at a time**, both cards are faster than real time: RTX 5070 (BF16) about 0.35-0.39, RTX 2070 Super (FP32) about 0.56-0.72. The first sentence was audible **1.2-2.0 s** after the reply started when it had a card to itself.
- **Batched**, the 5070 slowed to RTF 1.1-2.7, and nothing in a batch plays until the whole batch is done, which left 20-30 s silences mid-reply. Reply batching is therefore **off** (`speech.qwenBatchReplyPhrases: false`); sentences are spread one at a time across both cards instead.
- The first sentence goes to the planner's card until both cards have been measured, then to whichever is measurably faster.
- A repeated short Reflex phrase ("Okay.") is cached and plays in under 0.1 s.
- Between sentences she waits for the clip's exact length (read from the WAV header) plus 60 ms, instead of an extra 350 ms. The timing helper is covered by automated tests; the shorter gap has not been heard live yet.
- Deciding whether a turn is worth remembering (about 7.5 s on the Main GPU) waits until she has finished speaking, for at most 20 s, so it does not compete with her first sentence for the GPU. This is covered by automated tests; the gain has not been measured live yet.

So the voice is quick per sentence, but long replies are still generated sentence by sentence, and it slows down when a card is also busy with chat or nearly full. The installed Qwen package cannot generate audio incrementally; Revia pipelines complete sentences instead. Benchmarks live in `RuntimeData/Benchmarks/` and [docs/TTS_PERFORMANCE.md](docs/TTS_PERFORMANCE.md).

---

## MCP servers

Revia can use tools from [Model Context Protocol](https://modelcontextprotocol.io) servers you choose (protocol revision 2025-06-18; 2025-03-26 and 2024-11-05 servers are accepted too). Nothing is configured or enabled out of the box. Add servers to `Config\settings.json`:

```json
"mcp": {
  "servers": [
    {
      "id": "notes",
      "enabled": true,
      "transport": "stdio",
      "command": "C:\\Tools\\notes-mcp\\notes-mcp.exe",
      "args": ["--root", "C:\\Users\\you\\Notes"],
      "envAllowlist": ["NOTES_TOKEN"],
      "timeoutSeconds": 30,
      "allowedTools": ["search_notes", "read_note"],
      "requireConfirmation": true
    },
    {
      "id": "web",
      "enabled": false,
      "transport": "http",
      "url": "https://mcp.example.com/mcp",
      "allowedTools": []
    }
  ]
}
```

- **Off until you say so, tool by tool.** A server is used only with `"enabled": true`, and only the tools named in `allowedTools` are offered; an empty list offers none. `/mcp` lists every tool a server has and why each one is or is not offered.
- **Each call asks you first** (`requireConfirmation`, default `true`): the prompt names the server, the tool and the arguments. "Allow for this whole task" counts as once; an MCP call never earns a standing approval. Without an approval prompt (the CLI with no handler, for example) nothing is sent. Setting `requireConfirmation` to `false` lets that server's allowlisted tools run without asking; do that only for a server whose tools you would let her use unattended.
- **Private chat only.** MCP tools join the [chat tools](#do-things) in an ordinary private conversation. Discord, stream, guest and API (shared) conversations never see them.
- **Audit.** Every call writes an intent record to the action audit before anything is sent, then a result record: server, transport, tool, the SHA-256 of the arguments, whether you confirmed it, the result size and the outcome. Never the arguments or the result. If the record cannot be written, nothing is sent.
- **Results are untrusted data.** Text is passed on, cut to 16 KB and then to the tool loop's own bound, and labelled as untrusted output with runtime markers neutralized, like every other tool result. Images and audio are noted but not decoded; resource links are listed by name and address.
- **Strict schemas.** A tool's input schema is rewritten into a closed form (no arguments beyond the ones it names, every string and list bounded) and the model's arguments are checked against it before anything is sent. A schema that uses something that cannot be checked strictly (`anyOf`, `$ref`, `pattern`, open `additionalProperties`, a list of types, more than four levels of nesting) refuses that tool.
- **Stdio servers** start directly from an absolute `command` path, never through a shell: `cmd.exe`, PowerShell, `wscript`, `mshta`, `rundll32` and the other programs Revia already treats as command surfaces are refused, and so are `.bat`/`.cmd` scripts, which Windows runs through `cmd.exe`. `node.exe` and `python.exe` with the server script as an argument are allowed, because you, not the model, write the whole command line; the model only sends JSON arguments to a running server. The child gets an empty environment apart from the Windows minimum and the variables you list in `envAllowlist`, runs in a kill-on-close job object with its whole process tree, and its unread output is bounded (a server that floods it is stopped).
- **HTTP servers** use Streamable HTTP over the same WinHTTP transport as the cloud model: HTTPS, or plain `http://127.0.0.1` for a server on this PC; redirects are refused. Server-initiated messages are read only from the response stream of Revia's own requests (no separate listening stream), so a `list_changed` notice from an HTTP server may be seen late or not at all.
- **A server never drives her.** Revia declares no client capabilities. A server's requests to sample her model, ask you something (elicitation) or list roots are answered "method not found"; `ping` is answered.
- **Lifecycle.** Servers start on the first private chat turn that can use tools, or with `/mcp refresh`, not at startup, so a slow server can delay that first reply by up to its `timeoutSeconds`. A server that fails is left alone for a minute. A call that times out, or that you stop, sends `notifications/cancelled`. A `notifications/tools/list_changed` makes the next turn read the tool list again.

Tested on Linux against a real stdio server program (`Tests/Fixture/mcpServerFixture.cpp`) started through the same process owner: handshake, paginated tool lists, calls, tool errors, timeouts and cancellation, `list_changed`, refused sampling and elicitation, mixed content, oversized results, schema refusal, the allowlist, confirmation (none, declined, granted), the audit record, and a full tool-loop turn against a fake model server. Streamable HTTP is tested with a loopback server through a stand-in for WinHTTP. The Windows job-object spawn path is only compiled (MinGW) here; **no real third-party MCP server has been tried**, on Windows or elsewhere.

---

## Local OpenAI-compatible API

Other programs on this PC (an editor plugin, a script, a chat front end that speaks the OpenAI API) can talk to Revia through a loopback endpoint. It is off by default:

```json
"localApi": {
  "enabled": true,
  "port": 17865,
  "trustedPrivate": false
}
```

Restart Revia, then run `/api` for the address and the token, and point the program at `http://127.0.0.1:17865/v1` with that token as its API key.

- **Endpoints:** `GET /v1/models` (one model, `revia`) and `POST /v1/chat/completions`, streamed (`"stream": true`, server-sent events ending in `data: [DONE]`) or not. Any `model` name is accepted and answered as `revia`. Text content only: images, tools, tool messages and `n` above 1 are refused with an OpenAI-style error rather than silently dropped. `system` and `developer` messages are ignored: Revia keeps her own instructions. `temperature`, `max_tokens` and similar fields are ignored. No `usage` counts are returned.
- **Who can reach it:** only `127.0.0.1`, with the install's bearer token. The token is generated on first start and kept in `RuntimeData\LocalApi\api-token`, encrypted with Windows DPAPI for your user account; delete the file and restart to replace it. A request with a browser `Origin` header, a `Host` other than the loopback address, a chunked or length-less body, or a body over 64 KB is refused after its headers, before the body is read (the same pre-routing check as the web guest). The token is compared in constant time.
- **What a request may touch (default, shared audience):** the same isolation as the web guest. Each request is answered by its own router with a fixed Revia persona, from only the turns the request carries (the last 8, at most 32 KB). No private memory, no conversation archive, no screen or clipboard, no tools, no identity or relationship writes, and nothing is added to your conversation. A reply that would show a local path or a credential-looking string is replaced, and a streamed reply stops before such text is sent.
- **Your conversation comes first.** One request runs at a time; a second gets HTTP 429. When you type or speak, a shared request in flight is cancelled (HTTP 503, or an error event in a stream). A request also ends after two minutes.
- **Streaming** releases text through the same sentence gate as the chat window, so only filtered sentences are sent. If the final pass changes text that was already sent, the stream ends with `finish_reason: "content_filter"` instead of the changed reply; nothing sent can be taken back.
- **`trustedPrivate: true` (risky, off by default)** makes every request an owner turn: it is typed into your own conversation, uses your memories, may use her tools (asking your approval on screen as usual), may be spoken aloud, and is remembered. Any program that obtains the token can then speak to Revia as you. Commands (text starting with `/`, and the exit words `exit`, `quit`, `bye`) are refused through the API, and the request's earlier turns are ignored in favour of your real history. A trusted reply is sent as one chunk when it is finished, and a trusted request is not cancelled when you start typing (it waits like any turn; Stop cancels it).

Tested on Linux with a cpp-httplib client against a fake llama-server: authentication, Origin, Host and method refusal, chunked, length-less and oversized bodies refused before the body, the model list, non-streamed and streamed replies, private-path withholding in both, busy and preempted requests, caller tools and images refused, and trusted mode reaching the owner-turn hook while refusing commands. The token file is tested on Linux (owner-only permissions); the DPAPI path is only compiled for Windows here. **It has not been tried with a real client application or on the Windows build.**

---

## Karaoke

Singing has its own audio device, thread, and owner, so a broken song cannot cost Revia her voice.

**What it is:** Revia performs recordings you give her. The vocal you put in `vocal.wav` is the voice that sings; her Qwen3-TTS voice cannot sing a melody. To have a song sound like her, convert the vocal to her voice with a voice-conversion tool first, then drop the result in as `vocal.wav`.

Songs live in `build\debug\RuntimeData\Songs\` (the folder is created on first start). One folder per song:

```text
RuntimeData/Songs/my-song/
  instrumental.wav   optional backing track (also accepted: backing.wav)
  vocal.wav          optional vocal track (also accepted: vocals.wav)
  song.json          optional title, credit, gains, and timed lines
```

```json
{
  "title": "My Song",
  "artist": "Who made it",
  "instrumentalGain": 0.9,
  "vocalGain": 1.0,
  "sections": [
    { "startMs": 0,     "label": "Intro" },
    { "startMs": 12500, "label": "Verse", "line": "the words shown while this part plays" }
  ]
}
```

Start one with `/sing my-song`, or just ask: "Revia, sing My Song", "can you sing me something?" (picks one at random). A plain request only starts a song that is really in the library, matched by folder name or the start of its title; anything else goes to her as normal chat, and she knows which songs she has. Folder names can use any language ("Café", "夜に駆ける").

At least one `.wav` is required; a folder with a single WAV and no `song.json` works. Two tracks are mixed sample-accurately and must share a sample rate (mismatches are refused, not badly resampled). Mono is upmixed; 8/16/24/32-bit PCM and 32/64-bit float are accepted. `/sing check <name>` loads without playing and reports clipping; lower `instrumentalGain` or `vocalGain` in `song.json` if it clips.

She stops singing to answer you (set `performance.interruptSongToSpeak` to `false` to keep the music and show the reply on screen only). Song names are validated as plain folder names, and the library never writes to that folder. The project ships no songs and nothing generates singing; what you put there and whether you have the right to perform it is up to you.

---

## Self-improvement

Revia reads her own source and suggests one concrete improvement at a time. She never changes her real code: every proposal is a patch you review and choose to apply.

**What makes her look**

1. **A problem she measured in herself.** Self-assessment records repeated weaknesses ("voice phrase generation repeatedly exceeds 12 seconds"). She reads the code behind it, centred on where that metric is recorded.
2. **Her own review while you're away.** Every couple of hours of idle time she reads the next part of a file, working through her source. A suggestion found this way has to clear a higher bar.
3. **Your request.** `/improve review voice`, `/improve review Private/Speech/speechService.cpp`, or `...:700` to start at line 700.

**What a suggestion has to survive**

- The model (the 8B Expert when it can be loaded, otherwise Main) is shown about 220 lines and asked for at most one change, with the problem, the reason, and her own benefit and risk estimates. "Nothing worth changing" is the normal answer.
- The change must match exactly one place in the file, stay under about 60 lines, and touch only product code (`Private/`, `Public/`, `Desktop/`, the Python voice worker; never tests, build files, scripts, or settings).
- **Screening, not a guarantee.** A change is refused if the code it replaces or the code it adds touches anything that starts programs, loads code at run time, uses the network or the registry, writes or deletes files, or uses the preprocessor (`#define`, `#include`, `#pragma`, `##`) or inline assembly; in the Python worker, any import, `__import__`, `getattr`, `exec`/`eval`, `subprocess`, `os`, `socket` and similar. This is a word list. A change can still reach those effects through code it calls, so **review every patch before you apply it**.
- If the code she means to replace isn't in the file as she wrote it, she gets one second look, told which line isn't there. Code copied without the indentation every line shared still matches, and the replacement gets that indentation back.
- Found on her own it needs an estimated benefit of 0.6 or more; aimed at a measured problem, 0.4. Risk must be 0.5 or less. The same change is never proposed twice, and a new idea about code that already has a proposal waiting for your decision is held back until you decide.
- The Expert is loaded for the review and put away as soon as it ends, so the rest of what she does isn't left waiting on a full GPU.
- **Proof (switched off in this build).** The workbench can apply a change to a private copy of the source in `%LOCALAPPDATA%\Revia\ImprovementWorkbench`, build it, and run all test suites; if a suite fails, the unchanged copy is tested too, and a change that doesn't compile gets one repair attempt from the compiler's errors. Building runs the proposed code, so it stays off until it can run in an isolated sandbox: the session installs no candidate admission, every proposal stays "not yet proven", and none is announced in chat. The workbench itself is covered by tests with scripted builds.
- When enabled, builds she decides on alone wait until you've been away for 10 minutes, run at below-normal priority on half your cores, and stop the moment you come back. The first proof is a full build of the copy (about 9 minutes on the development PC); after that only what changed is rebuilt, and a proof takes about 7 minutes, most of it relinking and the ~90 s of test suites.

**What you see and do**

Proposals are listed with `/improve list`; with proof switched off, none is announced in chat. Then:

| Command | What it does |
|---|---|
| `/improve` | Status, and proven proposals waiting for you |
| `/improve list` | Every proposal and what became of it |
| `/improve show <id>` | The write-up: problem, why, evidence, verification, and the diff |
| `/improve accept <id> [why]` | Records your yes; prints the `git apply` command for its patch. Read the patch first with `/improve show <id>` |
| `/improve reject <id> <why>` | Records your no, and why |
| `/improve review <file or area>` | Reviews something now, and proves it straight away |

Your verdicts, with your reasons, go into her next reviews, so she learns what you count as an improvement and stops repeating rejected ideas. New reviews pause while five proven proposals are waiting for you.

Everything is in `build\debug\RuntimeData\Improvement\Proposals\`: a readable `.md` and a `.patch` for each proposal. Apply one from the repository root with `git apply build\debug\RuntimeData\Improvement\Proposals\0001.patch`, then rebuild.

**Honest limits.** A local 4B or 8B model is a modest reviewer. Most reviews find nothing, and some suggestions that build and pass the tests are still not worth taking; that is why you decide. "Proven" means it compiles and breaks no test, not that it makes her better; a performance claim is still hers until you measure it. Settings are under `improvement` in `Config\settings.json` (`explore`, `verify`, the thresholds, `idleMinutesBeforeBuilding`, `buildJobs`, `workbenchPath`).

---

## Driving the desktop

Pointer, keyboard, and application launch are **off** by default and each is turned on separately in **Permissions**. There are two scopes:

**`approved_applications` (default).** Every action names an approved executable. Input only goes into that app's window, and the foreground window is re-checked right before anything is pressed; if focus moved, nothing is sent. Windows-key and app-switching chords are refused. Clicking something she saw re-finds that UI element and uses its current position, never an old coordinate.

**`whole_desktop`.** The pointer can go anywhere and the keyboard goes to whatever has focus, like a person at the PC. It needs pointer control, coordinate permission, and a confirmation dialog. This gives up confinement. What still applies:

- Terminals, script hosts, and `regedit` are refused, and so are `win+r`, `win+x`, `win+s`, `win+i`. (`allowCommandSurfaces` turns this off, deliberately.)
- Per-minute and minimum-interval input limits.
- An audit trail: pointer positions and key chords in full, typed text by length only.
- The emergency stop.

**Emergency stop:** hold **Ctrl+Alt+Shift**, press **Stop** in the chat header or Settings › Permissions, or run `/desktop stop`. It stays stopped until `/desktop resume`. It does not go through the model or the turn queue.

```text
/click "820" "140"                              anywhere on screen
/click "notepad.exe" "Untitled" "40" "18"       inside one approved window
/drag  "10" "20" "90" "120" ["button"]
/press "alt+tab"        /press "notepad.exe" "Untitled" "ctrl+s"
/type  "hello"          /type  "notepad.exe" "Untitled" "hello"
/scroll "-4"            /scroll "notepad.exe" "Untitled" "-4"
```

`launch_application` starts an approved app with no arguments or one approved file. After each pointer action she reports what is under the pointer, which is description only and never permission.

A click or invoke on a control with no readable name and no automation id (an icon-only button, or nothing identifiable at a coordinate) asks for your approval even when you asked for the task, because nothing says what it does; inside a running task it stops instead. Observation, navigation and the disposable workspace are unchanged. This is covered by the authorization tests, not yet checked live.

The capability `mode` can be `supervised` (default) or `owner_full_access`. The latter only stops asking for confirmation on reversible, in-scope work; every approved root, app, control, and desktop switch still applies. Choosing it (**Free** under Settings › Permissions › Requested tasks) asks first.

**Approving a task.** "Allow for this whole task" covers one *kind* of action: the same action type in the same application (typing in Notepad, say), no riskier than the step you saw, until the task ends. A different kind asks again. In an `/operate` task, approving the task starts it, and then the first step of each kind asks once in `supervised` mode; `owner_full_access` answers those per-kind questions itself for routine kinds. Opening a file with an application (`launch_application` with a file), deleting, running commands and browser clicks are never covered by a standing approval: a planned goal asks each time, and an `/operate` task stops instead. This is covered by the goal-runner tests; it has not been checked in a live session.

---

## Privacy and safety

- Everything runs locally. Only web lookups send data out (the query), and they can be turned off with `/internet off`. The [optional cloud model](#optional-cloud-model) sends conversation text out, but only after you set it up, and `/cloud off` stops it.
- The language-model and embedding servers Revia starts get a fresh random API key each launch, run without `/slots` or a media directory, and must prove they hold that key before she sends them anything. If another program is already answering on one of their ports, she refuses it and says so (`Another process is answering on Revia's language-model port`) instead of using it. A server you run yourself (`autoStartServer: false`) is still trusted as before, with `apiKey` sent if you set one. Tested against fake servers; not yet run against a real squatter on Windows.
- Screenshots are deleted immediately; only short summaries are kept in memory. Excluding an app (password managers are excluded by default) hides it from **activity records**, not from screenshots sent to local vision.
- Files are limited to `Documents\ReviaSandbox` unless you approve more. Writes need confirmation.
- Approving an app allows inspecting it. Pressing a control also needs that exact control approved.
- Anything she does because of what she saw must map back to an approved UI element that is re-checked right before acting.
- Action logs record typed text by length, not content.
- The goal database (`Goals/revia_goals.db`) stores typed and filled-in text, guest file content and process environments as a length and a digest keyed with a per-run secret, never the text, and withholds a goal title the sensitive-content detector flags. A goal can still be resumed within the same run; after a restart a step whose text was withheld is refused rather than replayed. Goal records older than 30 days are deleted at startup. Step observations (what a check read back) are still stored. Tested with the goal-store tests.
- She cannot edit her own source, change her models or settings, or widen her own permissions.
- The whisper.cpp server is started under a new random URL prefix each launch (`--request-path`), so web pages and other programs cannot reach its routes, including its unauthenticated `/load`, without learning it. Microphone audio goes only to a server that answers under that prefix, not outside it, and, on Windows, owns the listening port by process ID. A program squatting on the port gets no audio; recognition falls back to the command-line runner. The pinned v1.9.2 server has no `--no-prints` option (an unknown option makes it exit), and it writes no transcript text to its log unless `--print-realtime` is passed, which Revia does not. The probe is tested against local fixture servers; the Windows ownership check is compiled for Windows but not yet run live.

The live permissions file is `build\debug\RuntimeData\Capabilities\capabilities.json`, seeded once from `Config\capabilities.json` and never overwritten by builds. Use Settings › **Permissions** rather than editing it.

---

## Where things live

Source code is organized by responsibility. `Public/<Domain>` holds interfaces
and types; `Private/<Domain>` holds their implementations. Start with
`Memory` for storage, `Speech` for voice/listening, `Computer` for desktop task
decisions, `Policy` for permission checks, and `Runtime` for session coordination.
Qt panels are in `Desktop`; setup and local services are in `Tools`.

The [source and ownership map](docs/ARCHITECTURE.md#source-layout) covers every
domain. The [AI handoff](docs/AI_HANDOFF.md) records the current source state,
evidence limits and continuation steps.

| Path | Contents |
|---|---|
| `Config\` | Checked-in defaults (`settings.json`, `capabilities.json`, `model_manifest.json`, `Profiles\`) |
| `build\debug\Config\` | Copy used by the running build |
| `build\debug\RuntimeData\` | Voices, preferences, captures, songs, presence files, live permissions |
| `build\debug\RuntimeData\Improvement\Proposals\` | Her code proposals: write-ups, patches, and your verdicts |
| `%LOCALAPPDATA%\Revia\ImprovementWorkbench\` | The private copy of her source where proposals are built and tested |
| `build\debug\Memory\revia_memory.db` | Long-term memory |
| `build\debug\Memory\revia_conversations.db` | Conversation history |
| `build\debug\Memory\revia_documents.db` | Passages and search vectors of the documents you attached |
| `build\debug\RuntimeData\Attachments\Files\` | Private copies of the files you attached |
| `Models\` | Model files |
| `ThirdParty\` | Qt, llama.cpp, whisper.cpp, Qwen3-TTS environment |
| `build\debug\Logs\` | Runtime logs |
| `Logs\setup.log` | Setup transcript |

---

## Troubleshooting

Start with the **Activity**, **Pipelines** and **Resources** windows, or `/status` and `/resources`. Logs are in `build\debug\Logs\`:

- `revia.log`: startup, every turn, model placement, timings, shutdown. Each turn's `Timing` line also carries what llama.cpp reported for that reply: `llama_cached_prompt` (prompt tokens reused from its cache), `llama_evaluated_prompt` (tokens it had to read), `llama_prompt_eval` and `llama_generation` (milliseconds). A low cached count late in a conversation means the prompt cache is not being reused. Conversation history is trimmed to 60% of its budget when it overflows, rather than by one exchange per turn, so the start of the prompt stays identical for several turns. Unit-tested against a fake backend; the reuse it buys has not been measured live yet.
- `llama-server-<port>.*.log`: one pair per language worker (8080 Main, 8082 Fast, 8083 Expert); `embedding-server.*.log`: memory worker
- `qwen-tts-<port>.*.log`: one pair per voice GPU
- `whisper-server.*.log`, `visible-browser.*.log`: speech recognition and browser
- `crash.log`: written if the app crashes

| Problem | What to check |
|---|---|
| `setup.bat` fails at step 1 | Python 3.9+ missing or only the Microsoft Store stub. Install Python 3.12 and reopen PowerShell. |
| Step 4 (Qwen3-TTS) fails | Needs Python **3.12** via the `py` launcher. Or re-run with `-SkipVoice`. |
| Step 5 model check fails | Download was interrupted. Re-run; it resumes and re-verifies. |
| She never finishes starting | Look in `llama-server-8080.stderr.log` (Main) or the Fast/Expert ones. Usually not enough VRAM: use `-Profile Standard` or `Minimal`. |
| She talks in the Windows voice | Qwen is still loading (first launch downloads models) or no voice is assigned to the profile. Check the Voice window. |
| Voice is very slow | GPU memory is nearly full. Check Resources; close other GPU apps or use a smaller profile. |
| She does not hear you | Use **Test microphone**, choose the right device, check `whisper-server.stderr.log`. |
| Web lookups fail | Node.js 22+ and Edge or Chrome must be installed. Check `visible-browser.stderr.log`. |
| She never brings anything up | Search `revia.log` for `Initiative stayed quiet` and `Curiosity set aside`, which name the reason. If it says "user is mid-input" while you are idle, a held or stuck key (or a controller or macro mapped to one) is feeding Windows constant input. After five minutes of that she logs "input has not paused once" and stops reading it as typing, but the key is still held. |
| Discord connector gets no replies | **Discord, stream and game connections** is off in Settings › Integrations, or `inbox`/`outbox` in `config.json` do not point at the Revia you are running. |
| GPU usage shows "unmeasured" | Revia could not match the device to a Windows adapter and will not guess. |

---

## Known limits

- The Qwen voice is local and pipelined, but not always faster than real time, and it slows under GPU memory pressure.
- Screen awareness summarizes what is visible. It is not a recording, not an OCR archive, and not permission to act.
- Self-directed learning is limited to evidence, read-only research, reviewable memory, and suggestions.
- Discord voice has not joined a live call yet, and cannot be interrupted while she speaks.
- No avatar renderer, OBS, or streaming-platform connector exists yet.
- A clean install on another PC, laptops, CPU-only machines, and long stress tests are not yet verified.
- Tool calling in chat is tested against a scripted llama.cpp stand-in only. How well Qwen3.5 4B decides when to call a tool has not been measured in a live session.

## Project docs

- [Architecture](docs/ARCHITECTURE.md): ownership, workers, policy, and data flow.
- [Roadmap](docs/ROADMAP.md): what is working, what is next, what is intentionally later.
- [Portability](docs/PORTABILITY.md): behavior on different hardware.
- [Conversation quality](docs/CONVERSATION_QUALITY.md): the regression contract for her voice and behavior.
- [Answer-quality gate](docs/EVALUATION_GATE.md): the golden set, the judge model, and the nightly regression gate.
- [Voice performance](docs/TTS_PERFORMANCE.md): voice architecture and benchmarks.
- [Computer control](docs/COMPUTER_CONTROL.md): desktop control design.
- [Character design](docs/REVIA_CHARACTER_DESIGN.md): who Revia is.

**Internally, many specialized systems; externally, one Revia.**
