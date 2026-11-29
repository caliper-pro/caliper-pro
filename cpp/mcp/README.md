# Caliper-Pro MCP server

Lets Claude (or any MCP client) read a binary through the same native
analysis engine the Caliper-Pro GUI uses: disassembly, control-flow graph,
cross-references, strings, imports/exports, a decompiler, byte/text search
and byte patching (always to a new file, never the original).

## How it works

- `build-cross\caliper_mcp_backend.exe` is a one-shot CLI: it loads a binary,
  runs one analysis command and prints a single JSON object. Source:
  `src/mcp_backend.cpp`.
- `mcp\caliper_mcp_server.py` is a small, dependency-free MCP server (stdio,
  JSON-RPC, protocol `2024-11-05`) that exposes each backend command as an
  MCP tool and shells out to the backend exe per call.

No binary stays "open": every call re-loads the file (fine for crackme-sized
binaries). `caliper_set_target` just remembers a default path so you don't have
to repeat it on every tool call.

## Tools

| Tool | What it does |
|---|---|
| `caliper_set_target` | Select the binary; returns basic info. |
| `caliper_info` | Format, architecture, entry point, sections, counts. |
| `caliper_list_functions` | Discovered functions (start, name, size). |
| `caliper_disasm` | Instructions from an address. |
| `caliper_listing` | Full IDA-style text listing of a function. |
| `caliper_decompile` | C-like pseudocode for one function (x86/x64). |
| `caliper_xrefs` | Who calls/jumps/reads an address, or what it calls. |
| `caliper_strings` | Embedded strings (prompts, "wrong password", keys...). |
| `caliper_imports` / `caliper_exports` | Import/export tables. |
| `caliper_resources` / `caliper_segments` | PE resources / memory map. |
| `caliper_hex` | Hex dump from an address. |
| `caliper_search_bytes` | Byte-pattern search with `??` wildcards. |
| `caliper_search_text` | ASCII substring search. |
| `caliper_auto_analysis` | Recursive-descent function discovery + naming. |
| `caliper_call_graph` | Call graph from a function, N levels deep. |
| `caliper_patch_bytes` | Patch bytes, write to a **new** file. |

Every tool except `caliper_set_target` accepts an optional `path`; addresses
accept hex (`0x140001000`), decimal, a function/import/export name, or a
renamed label.

## Run it as a network server (so a remote/cloud Claude session can connect)

By default the server talks stdio, which only works for a client running on
*this* machine. To let a remote MCP client (e.g. this Claude session running
in the cloud, or Claude.ai's Connectors) reach it, run it in HTTP mode:

```
python mcp\caliper_mcp_server.py --http --port 8765 --token auto
```

- `--token auto` generates and prints a random bearer token (or pass your own
  with `--token <secret>`). Every request must send
  `Authorization: Bearer <token>`.
- The endpoint is `POST http://<host>:8765/mcp`; `GET /health` is a plain
  liveness check with no auth.
- By default it binds `127.0.0.1` (only this machine can reach it). To let
  something else reach it you need either:
  - **Same LAN**: `--host 0.0.0.0` and connect to `http://<this-pc-LAN-IP>:8765/mcp`
    from a device on the same network.
  - **From the internet (e.g. a cloud Claude session)**: keep `--host 127.0.0.1`
    and expose the port with a tunnel, e.g.
    `ngrok http 8765` (or Cloudflare Tunnel / Tailscale Funnel), then use the
    `https://...ngrok.../mcp` URL it gives you.
- **Always set `--token`** before exposing the port beyond localhost - this
  server can read your files and write patched copies of binaries.

Then add it as a remote MCP connector in Claude (Settings → Connectors →
Add custom connector), using that URL and the bearer token. Once added,
reconnect/start the conversation so the `caliper_*` tools become available to
that session.

## Register it in Claude Desktop (stdio, local only)

Edit `%APPDATA%\Claude\claude_desktop_config.json` and add:

```json
{
  "mcpServers": {
    "caliper-pro": {
      "command": "python",
      "args": [
        "C:\\Users\\Vasya\\OneDrive\\Документы\\Codex\\2026-09-15\\potato-aight-config-peeled-weights-walked\\cpp\\mcp\\caliper_mcp_server.py"
      ]
    }
  }
}
```

Restart Claude Desktop. The `caliper_*` tools will show up in the tool list.

## Register it in Claude Code

```
claude mcp add caliper-pro -- python "C:\Users\Vasya\OneDrive\Документы\Codex\2026-09-15\potato-aight-config-peeled-weights-walked\cpp\mcp\caliper_mcp_server.py"
```

## Typical crackme session

1. `caliper_set_target(path="C:\\...\\crackme.exe")`
2. `caliper_auto_analysis()` — finds more functions, names import thunks.
3. `caliper_strings(min_length=4)` — look for "Correct!"/"Wrong password" etc.
4. `caliper_xrefs(address="<string address>", direction="to")` — find the
   function that reads/compares that string.
5. `caliper_decompile(address="<that function>")` — read the check in
   pseudocode.
6. If needed: `caliper_patch_bytes(...)` to flip a `jne`→`je` (or similar) and
   write a patched copy to test, without touching the original file.

## Rebuilding the backend

```
cmake --build build-local --config Release --target caliper_mcp_backend
copy build-local\Release\caliper_mcp_backend.exe build-cross\caliper_mcp_backend.exe
```

## Known limits

- Decompiler/disassembler: x86/x64 only (same limit as the rest of
  Caliper-Pro); ARM64 binaries only get raw disassembly.
- `caliper_patch_bytes` never overwrites the source file - it refuses if
  `out_path` resolves to the same file.
- Each call re-analyzes the binary from scratch (no persistent session), so
  very large binaries will be slower here than in the GUI, which caches the
  loaded database. Fine for crackme-sized files.
