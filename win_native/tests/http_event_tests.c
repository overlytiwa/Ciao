/* SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "http_request.h"

static void check(int okay, const char *name) {
    if (!okay) {
        fprintf(stderr, "FAIL %s\n", name);
        exit(1);
    }
}
static void reject(const char *message) {
    http_request_t *request = http_request_init();
    check(request != NULL, "allocate parser");
    check(http_request_add_event_data(request, message, strlen(message)) == -1, message);
    http_request_destroy(request);
}
int main(void) {
    const char *reply = "HTTP/1.1 200 OK\r\ncontent-length: 3\r\n\r\nabc";
    http_request_t *request = http_request_init();
    check(request != NULL, "allocate parser");
    for (size_t i = 0; i < strlen(reply); ++i)
        check(http_request_add_event_data(request, reply + i, 1) == 0, "fragmented reply");
    const char *combined = "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n"
                           "EVENT/1.0 200 OK\r\nContent-Length: 3\r\n\r\nxyz";
    check(http_request_add_event_data(request, combined, strlen(combined)) == 0, "coalesced replies");
    int remaining = -1;
    http_request_get_data(request, &remaining);
    check(remaining == 0, "complete replies consumed");
    http_request_destroy(request);
    reject("HTTP/1.1 200 OK\r\nContent-Length: -1\r\n\r\n");
    reject("HTTP/1.1 200 OK\r\nContent-Length: 999999999999999999999999\r\n\r\n");
    reject("HTTP/1.1 200 OK\r\nContent-Length: 0\r\nContent-Length: 1\r\n\r\n");
    reject("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n");
    reject("POST /event HTTP/1.1\r\nContent-Length: 0\r\n\r\n");
    request = http_request_init();
    char *large = malloc(65537);
    check(request != NULL && large != NULL, "allocate oversized fixture");
    memset(large, 'a', 65537);
    check(http_request_add_event_data(request, large, 65537) == -1, "bounded event buffer");
    free(large);
    http_request_destroy(request);
    puts("PASS reverse-HTTP framing and limits");
    return 0;
}
