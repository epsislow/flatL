#include "flat_tls.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

int main(int argc, char **argv) {
    FlatTlsContext *owner, *listener_handle;
    FlatTlsConnection *connection;
    if (argc != 3) { fprintf(stderr, "usage: %s CERT KEY\n", argv[0]); return 2; }
    owner = flat_tls_server_context_create(argv[1], argv[2], 0, NULL);
    CHECK(owner != NULL);
    listener_handle = flat_tls_context_clone(owner);
    CHECK(listener_handle != NULL);

    /* Simulate the caller releasing its configuration immediately after the
     * listener has atomically retained its own immutable policy handle. */
    flat_tls_context_destroy(owner);
    connection = flat_tls_connection_create(listener_handle, FLAT_TLS_SERVER, NULL);
    CHECK(connection != NULL);
    CHECK(flat_tls_connection_state(connection) == FLAT_TLS_STATE_HANDSHAKE);

    flat_tls_connection_destroy(connection);
    flat_tls_context_destroy(listener_handle);
    puts("TLS context clone ownership and independent release: PASS");
    return 0;
}
