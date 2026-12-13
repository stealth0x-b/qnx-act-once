# Security

- No network code: no sockets, nothing listens on any port. Processes talk only
  through local QNX message passing (`name_attach` / `MsgSend`).
- No `system()`, `popen()` or shell execution in the C code.
- No secrets, keys or credentials in this repository.
- The demo scripts reach the test VM only through ssh on `127.0.0.1`.
