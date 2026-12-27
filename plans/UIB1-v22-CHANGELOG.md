# UIB1-v22

- Fixed draw-frame cancellation ordering: `cancel_requested` no longer causes
  the runtime to treat an accepted draw event as settled while its handler may
  still be active. The frame remains claimed until the event watermark settles.
- Added `022_quit_key`, an end-to-end PTY application test that displays a
  prompt, receives `q` through the public key subscription/FIFO, prints a
  shutdown message, and exits cleanly.
- No new scheduler, timer, thread, or public API was introduced.
