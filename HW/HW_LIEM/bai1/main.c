#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define FILE_NAME "user.txt"

typedef struct User {
    char name[50], pass[50];
    int status, score;
    struct User *next;
} User;

User *head = NULL, *tail = NULL;
char logged[50] = "";

User *find(const char *u) {
    User *t = head;
    while (t && strcmp(t->name, u)) t = t->next;
    return t;
}

void add(char *u, char *p, int s, int sc) {
    User *n = calloc(1, sizeof(User));
    if (!n) return;

    strcpy(n->name, u); strcpy(n->pass, p); n->status = s; n->score = sc;
    if (tail) tail->next = n; else head = n;
    tail = n;
}

void load() {
    char u[50], p[50]; int s, sc;
    FILE *f = fopen(FILE_NAME, "r");
    if (!f) { printf("Cannot open %s\n", FILE_NAME); return; }

    while (fscanf(f, " %49[^:]:%49[^:]:%d:%d", u, p, &s, &sc) == 4) add(u, p, s, sc);
    fclose(f);
}

void save() {
    FILE *f = fopen(FILE_NAME, "w");
    if (!f) { printf("Cannot write %s\n", FILE_NAME); return; }

    for (User *t = head; t; t = t->next)
        fprintf(f, "%s:%s:%d:%d\n", t->name, t->pass, t->status, t->score);
    fclose(f);
}

void reg() {
    char u[50], p[50]; int sc;
    printf("Username: "); scanf("%49s", u);
    if (find(u)) { printf("Account existed\n"); return; }
    printf("Password: "); scanf("%49s", p);
    printf("Score: "); scanf("%d", &sc);
    add(u, p, 0, sc); save();
    printf("Successful registration\n");
}

void signin() {
    char u[50], p[50];
    printf("Username: "); scanf("%49s", u);
    User *x = find(u);
    if (!x) { printf("Cannot find account\n"); return; }
    if (x->status) { printf("Account is blocked\n"); return; }

    for (int i = 0; i < 3; i++) {
        printf("Password: "); scanf("%49s", p);
        if (!strcmp(x->pass, p)) { strcpy(logged, u); printf("Hello %s\n", u); return; }
        if (i < 2) printf("Password is incorrect\n");
    }
    x->status = 1; save();
    printf("Password is incorrect. Account is blocked\n");
}

void search() {
    char u[50];

    if (!logged[0]) { printf("Account is not sign in\n"); return; }
    printf("Username: "); scanf("%49s", u);
    User *x = find(u);
    if (!x) printf("Cannot find account\n");
    else printf("%s %s\n", x->name, x->status ? "blocked" : "active");
}

void sort() {
    User *arr[1000], *a; int n = 0, swapped, lo, hi, pos = -1;

    do {
        swapped = 0;

        for (a = head; a && a->next; a = a->next) {
            User *b = a->next;

            if (a->score < b->score) {

                User t = *a, *an = a->next, *bn = b->next;
                *a = *b; *b = t; a->next = an; b->next = bn;
                swapped = 1;
            }
        }
    } while (swapped);
    printf("Sort:\n");
    for (a = head; a && n < 1000; a = a->next) { printf("%s:%d\n", a->name, a->score); arr[n++] = a; }
    lo = 0; hi = n - 1;

    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (arr[mid]->score > 5) { pos = mid; lo = mid + 1; } else hi = mid - 1;
    }
    printf("Search (score > 5):\n");
    for (int i = 0; i <= pos; i++) printf("%s:%d\n", arr[i]->name, arr[i]->score);
    if (pos < 0) printf("No account found\n");
}

int main() {
    int c;
    load();
    while (1) {
        printf("\nUSER MANAGEMENT PROGRAM\n-----------------------------------\n");
        printf("1. Register\n2. Sign in\n3. Search\n4. Sort\nYour choice (1-4, other to quit): ");
        if (scanf("%d", &c) != 1 || c < 1 || c > 4) break;
        if (c == 1) reg(); else if (c == 2) signin(); else if (c == 3) search(); else sort();
    }
    return 0;
}
