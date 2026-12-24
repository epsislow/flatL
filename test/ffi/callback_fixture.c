/* Repository-owned fixture: exercises callback invocation through an ordinary
 * C ABI call without depending on optional third-party libraries. */
int flat_ffi_fixture_apply(int (*callback)(int, int), int left, int right) {
    return callback(left, right);
}

double flat_ffi_fixture_apply_double(double (*callback)(double, double), double left, double right) {
    return callback(left, right);
}
void flat_ffi_fixture_notify(void (*callback)(int), int value) {
    callback(value);
}
