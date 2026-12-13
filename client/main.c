#include "client_network.h"
#include "ui/ui.h"
#include <glib/gstdio.h>
int main(int argc, char **argv) {
    gtk_init(&argc, &argv);
    char *end;
    long port = strtol(argc > 2 ? argv[2] : "5050", &end, 10);
    if (*end || port < 1 || port > 65535 ||
        !connection_init(argc > 1 ? argv[1] : "127.0.0.1", (int)port)) {
        fprintf(stderr, "Usage: aura_client [IPv4] [port]\n");
        return 1;
    }
    if (!g_file_test("assets/style.css", G_FILE_TEST_EXISTS)) {
        char *dir = g_path_get_dirname(argv[0]);
        g_chdir(dir);
        g_free(dir);
    }
    setup_ui();
    gtk_main();
    shutdown_ui();
    connection_close();
    replace_state(NULL);
    return 0;
}
