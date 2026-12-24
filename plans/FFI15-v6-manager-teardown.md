# FFI15-v6 — Manager teardown with active calls

**Baseline:** FFI15-v5 (validated by the user on Termux).

## Scope

Add a lifecycle regression for the documented destruction order: destroy the
call manager before its library manager. The call manager must wait for an
active native worker and release its symbol-generation pin. The library manager
must then release remaining public library and symbol handles.

No public API behavior is changed. The headers clarify ownership and quiescence
requirements. The caller must prevent concurrent API entry while a manager is
being destroyed; arbitrary concurrent use of a freed manager pointer is outside
this contract.

## Validation

Run `make ffi=1 test-ffi-destroy-active`. The regression starts a delayed call,
invokes call-manager destruction while it is active, checks that destruction
waited for the worker, then destroys the library manager while public handles
remain open.
