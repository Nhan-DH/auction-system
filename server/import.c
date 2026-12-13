// Offline conversion of legacy JSON. No network connections are made.
#include "database.h"
#include <openssl/evp.h>
#include <ctype.h>
static Int ms(J *x) { return (Int)(json_number_value(x) * 1000.0 + 0.5); }
static bool import_image(Engine *e, J *r, Str directory) {
    Str id = text(r, "id");
    char path[1024];
    Str choices[] = {"hero", "camera", "shoe", "vinyl", "watch", "headphones"};
    for (size_t i = 0; i < 6; i++) {
        snprintf(path, sizeof path, "/static/%s.jpg", choices[i]);
        if (is(r, "img", path)) {
            setstr(r, "img", choices[i]);
            return true;
        }
    }
    if (directory && snprintf(path, sizeof path, "%s/%s.jpg", directory, id) < (int)sizeof path) {
        FILE *f = fopen(path, "rb");
        if (f) {
            unsigned char *raw = malloc(384001);
            if (!raw) {
                fclose(f);
                return false;
            }
            size_t len = fread(raw, 1, 384001, f);
            fclose(f);
            if (len >= 3 && len <= 384000 && !memcmp(raw, "\xff\xd8\xff", 3)) {
                unsigned char *encoded = malloc(512001);
                if (!encoded) {
                    free(raw);
                    return false;
                }
                EVP_EncodeBlock(encoded, raw, (int)len);
                setstr(e->images, id, (char *)encoded);
                free(raw);
                free(encoded);
                put(r, "img", json_sprintf("@%s", id));
                return true;
            }
            free(raw);
        }
    }
    fprintf(stderr, "Room %s: custom image not found, using placeholder\n", id);
    setstr(r, "oldImage", text(r, "img"));
    setstr(r, "img", "watch");
    return true;
}
static bool convert(Engine *e, J *input, Str images) {
    J *users = json_array_get(input, 0), *rooms = json_array_get(input, 1);
    if (!json_is_array(rooms) || !get(users, "admin"))
        return false;
    Str name;
    J *u;
    json_object_foreach(users, name, u) {
        if (strlen(text(u, "key")) != 128 || strlen(name) > 24)
            return false;
        setstr(u, "hash", text(u, "key"));
        json_object_del(u, "key");
        setnum(u, "lock", ms(get(u, "lock")));
        json_object_set(e->users, name, u);
    }
    size_t i, j;
    J *r, *v;
    json_array_foreach(rooms, i, r) {
        char id[32];
        snprintf(id, sizeof id, "%zu", i + 1);
        if (!is(r, "id", id) || !json_is_integer(get(r, "tier")) || number(r, "tier") < 0 ||
            number(r, "tier") > 3)
            return false;
        Str times[] = {"start", "end", "deadline"};
        for (int k = 0; k < 3; k++)
            setnum(r, times[k], ms(get(r, times[k])));
        Str sets[] = {"subs", "joined"};
        for (int k = 0; k < 2; k++) {
            J *map = json_object();
            json_array_foreach(get(r, sets[k]), j, v) if (json_is_string(v))
                setbool(map, json_string_value(v), true);
            put(r, sets[k], map);
        }
        put(r, "undone", json_object());
        json_array_foreach(get(r, "bids"), j, v) {
            setstr(v, "user", text(v, "n"));
            json_object_del(v, "n");
            setnum(v, "t", ms(get(v, "t")));
            setbool(v, "buy", false);
            if (flag(v, "undo"))
                setbool(get(r, "undone"), text(v, "user"), true);
        }
        J *logs = json_array();
        json_array_foreach(get(r, "logs"), j, v) {
            Str msg = json_string_value(json_array_get(v, 1));
            if (!msg)
                continue;
            if (strstr(msg, " · Mua ngay · ")) {
                J *bids = get(r, "bids");
                if (json_array_size(bids))
                    setbool(json_array_get(bids, json_array_size(bids) - 1), "buy", true);
            }
            json_array_append_new(
                logs, json_pack("{s:I,s:s}", "t", (json_int_t)ms(json_array_get(v, 0)), "text", msg));
        }
        put(r, "logs", logs);
        if (!import_image(e, r, images))
            return false;
        json_object_set(e->rooms, id, r);
    }
    return true;
}
int main(int argc, char **argv) {
    if (argc != 3 && argc != 4) {
        fprintf(stderr, "Usage: aura_import old.json new.db [jpeg_folder]\n");
        return 1;
    }
    Engine e;
    init_engine(&e);
    J *input = json_load_file(argv[1], 0, NULL);
    bool ok = convert(&e, input, argc == 4 ? argv[3] : NULL);
    json_decref(input);
    if (!ok) {
        fprintf(stderr, "Invalid file\n");
        free_engine(&e);
        return 1;
    }
    FILE *f = fopen(argv[2], "wbx");
    if (!f) {
        fprintf(stderr, "Choose a new database path\n");
        free_engine(&e);
        return 1;
    }
    fclose(f);
    tick(&e, now_ms());
    sqlite3 *db = load_db(&e, argv[2]);
    save_db(db, &e);
    sqlite3_close(db);
    printf("%zu accounts, %zu auctions imported\n", json_object_size(e.users),
           json_object_size(e.rooms));
    free_engine(&e);
    return 0;
}
