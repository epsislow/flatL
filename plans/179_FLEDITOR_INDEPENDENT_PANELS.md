# Plan 179 — FLEditor Independent Panels

## Scope

Make Terminal, Monitoring and fbDump independent dockable/resizable panels in FLEditor.

## Decisions

- Keep the panel name `fbDump`; users already know the `.fb` compiled-file naming.
- Monitoring does not open automatically on Run by default.
- Add Settings → Monitoring → `Open Monitoring automatically on Run` (default OFF).
- Program I/O opens Terminal only; it must not force-open Monitoring.
- Terminal, Monitoring and fbDump each have independent visibility, resize handle, persisted layout size and dock restore action.
- On mobile/stack layout, each panel uses its own stored pixel height; resizing one panel does not change the stored size of another.
- fbDump is a normal panel, not a `<dialog>`.
- Preserve the existing fbDump compilation/disassembly content and behavior.

## Implemented

- Added `autoOpenOnRun` to Monitoring preferences and Settings UI.
- Changed Run and program-I/O panel visibility behavior.
- Added persisted fbDump panel state and dock restore control.
- Moved fbDump viewer content into the work-panel stack and added its own resize/minimize controls.
- Added independent stack-height persistence for Monitoring and fbDump.
- Updated FLEditor docs and smoke tests.

## Follow-up (not included in this stage)

Fix fbDump instruction-row source navigation. Current rendering pairs bytecode instruction rows with source analyzer instruction rows by array index. This is not valid when one source statement lowers to multiple bytecode instructions; later rows can navigate to the wrong source line. The fix must use a reliable bytecode-IP-to-source-location mapping or an explicit source/bytecode alignment, not a guessed one-to-one index.

## Validation

- `make fleditor-layout-smoke`
- `make fleditor-monitoring-smoke`
- `make fleditor-monitoring-settings-smoke`
- `make fleditor-theme-smoke`
- `make fleditor-shutdown-smoke`
- `make fleditor-uiweb-smoke`
- JavaScript syntax checks and HTML unique-ID check
