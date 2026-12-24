/*
 * AmoledOS - A file sent to the browser, gzipped as it goes if the browser
 * takes it so. Inside of the component; the why is in aos_web.c, at "Answers
 * compressed as they go".
 */
#pragma once

#include <stdio.h>

#include "esp_http_server.h"

/* After the type and the headers. Sends the whole of 'f', closes it, and ends
 * the answer: what it returns is what the handler returns. */
esp_err_t aos_web_send_file(httpd_req_t *req, FILE *f);
