# Stage832 — FLEditor Storage Recovery dialog

## Goal

Replace browser-native prompts and alert-only orphan inspection with a focused, accessible in-editor recovery dialog. Keep the Project Explorer section compact while providing a clear place to inspect and act on one orphan payload.

## UI behavior

- Project Explorer rows expose one **Inspect / recover** action.
- The dialog shows the saved path, storageId, payload key validity, byte representation validity, detected signature, SHA-256 status, bounded hex preview and optional printable UTF-8 sample.
- The restore destination is editable and prefilled with the last known path. It is blank for legacy payloads without a path.
- Restore is hidden for structurally non-restorable payloads and still requires a separate confirmation.
- Export offers an editable filename and downloads the original bytes unchanged.
- Permanent deletion is a separate destructive action and requires the existing explicit confirmation dialog.
- Invalid byte payloads cannot be exported or restored; they can still be explicitly deleted after confirmation.
- All dynamic content is inserted through `textContent`; payload-derived values are not interpreted as HTML.
- Failed operations leave the dialog available for correction/retry. Successful restore/delete refreshes the Explorer recovery list.

## Architecture

- No storage schema change. Stage831's payload `path` remains the recovery hint and the registry remains authoritative for live file ownership.
- Existing adapter methods continue to revalidate orphan status, payload identity, destination conflicts and byte validity at operation time.
- Browser `prompt()` is no longer used by the Storage Recovery flow.

## Validation

- Extend Explorer integration smoke coverage for the dialog controls, in-editor restore path, export filename, explicit destructive confirmation, and absence of browser prompts in the recovery flow.
- Run JavaScript syntax checks and the storage registry, project storage model, Explorer integration, ZIP archive, migration, project and HEX smoke tests.
