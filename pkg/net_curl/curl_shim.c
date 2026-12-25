#include <curl/curl.h>

#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define TRACER_MAX_HTTP_BODY (16ULL * 1024ULL * 1024ULL)

static pthread_once_t g_curl_init_once = PTHREAD_ONCE_INIT;

static void do_curl_global_init(void) {
    (void)curl_global_init(CURL_GLOBAL_DEFAULT);
}

typedef struct {
    uint8_t *data;
    size_t len;
    size_t cap;
    int overflowed;
} CurlBuf;

static size_t write_cb(char *ptr, size_t size, size_t nmemb, void *userdata) {
    size_t total = size * nmemb;
    CurlBuf *b = (CurlBuf *)userdata;
    if (total == 0) return 0;
    if (b->len + total > TRACER_MAX_HTTP_BODY) {
        b->overflowed = 1;
        return 0;
    }
    if (b->len + total > b->cap) {
        size_t ncap = b->cap == 0 ? 4096 : b->cap * 2;
        while (ncap < b->len + total) ncap *= 2;
        if (ncap > TRACER_MAX_HTTP_BODY) ncap = TRACER_MAX_HTTP_BODY;
        uint8_t *nd = (uint8_t *)realloc(b->data, ncap);
        if (!nd) {
            b->overflowed = 1;
            return 0;
        }
        b->data = nd;
        b->cap = ncap;
    }
    memcpy(b->data + b->len, ptr, total);
    b->len += total;
    return total;
}

static char *dup_slice(const uint8_t *ptr, uint64_t len) {
    char *s = (char *)malloc((size_t)len + 1);
    if (!s) return NULL;
    if (len > 0 && ptr) memcpy(s, ptr, (size_t)len);
    s[len] = '\0';
    return s;
}

static void copy_err(const char *msg, uint8_t *err, uint64_t cap, uint64_t *err_len) {
    if (!err_len) return;
    if (!msg) {
        *err_len = 0;
        return;
    }
    size_t n = strlen(msg);
    if (err && cap > 0) {
        size_t c = n < (size_t)cap ? n : (size_t)cap;
        memcpy(err, msg, c);
        *err_len = (uint64_t)c;
    } else {
        *err_len = 0;
    }
}

typedef struct {
    long status_code;
    uint64_t latency_ms;
    CurlBuf body;
} TracerHttpResponse;

void *tracer_curl_request(
    const uint8_t *method, uint64_t method_len,
    const uint8_t *url, uint64_t url_len,
    const uint8_t *headers_nl, uint64_t headers_len,
    const uint8_t *body, uint64_t body_len,
    uint64_t timeout_ms,
    uint8_t *err_buf, uint64_t err_cap, uint64_t *err_len
) {
    if (err_len) *err_len = 0;
    pthread_once(&g_curl_init_once, do_curl_global_init);
    CURL *curl = curl_easy_init();
    if (!curl) {
        copy_err("curl_easy_init failed", err_buf, err_cap, err_len);
        return NULL;
    }

    char *cmethod = dup_slice(method, method_len);
    char *curl_url = dup_slice(url, url_len);
    if (!cmethod || !curl_url) {
        free(cmethod);
        free(curl_url);
        curl_easy_cleanup(curl);
        copy_err("out of memory", err_buf, err_cap, err_len);
        return NULL;
    }

    // Refuse non-HTTPS endpoints for external API traffic unless explicit localhost.
    if (strncmp(curl_url, "https://", 8) != 0) {
        free(cmethod);
        free(curl_url);
        curl_easy_cleanup(curl);
        copy_err("only https:// URLs are permitted by audited TLS client", err_buf, err_cap, err_len);
        return NULL;
    }

    struct curl_slist *hdrs = NULL;
    if (headers_len > 0 && headers_nl) {
        uint64_t start = 0;
        for (uint64_t i = 0; i <= headers_len; i++) {
            if (i < headers_len && headers_nl[i] != '\n') {
                uint8_t b = headers_nl[i];
                if (b < 32 || b == 127) {
                    if (hdrs) curl_slist_free_all(hdrs);
                    free(cmethod);
                    free(curl_url);
                    curl_easy_cleanup(curl);
                    copy_err("Invalid control character in HTTP header", err_buf, err_cap, err_len);
                    return NULL;
                }
            }
            if (i == headers_len || headers_nl[i] == '\n') {
                uint64_t seg_len = i - start;
                if (seg_len > 0) {
                    char *line = dup_slice(headers_nl + start, seg_len);
                    if (!line) {
                        if (hdrs) curl_slist_free_all(hdrs);
                        free(cmethod);
                        free(curl_url);
                        curl_easy_cleanup(curl);
                        copy_err("out of memory", err_buf, err_cap, err_len);
                        return NULL;
                    }
                    struct curl_slist *next = curl_slist_append(hdrs, line);
                    free(line);
                    if (!next) {
                        if (hdrs) curl_slist_free_all(hdrs);
                        free(cmethod);
                        free(curl_url);
                        curl_easy_cleanup(curl);
                        copy_err("out of memory", err_buf, err_cap, err_len);
                        return NULL;
                    }
                    hdrs = next;
                }
                start = i + 1;
            }
        }
    }

    TracerHttpResponse *resp = (TracerHttpResponse *)calloc(1, sizeof(TracerHttpResponse));
    if (!resp) {
        if (hdrs) curl_slist_free_all(hdrs);
        free(cmethod);
        free(curl_url);
        curl_easy_cleanup(curl);
        copy_err("out of memory", err_buf, err_cap, err_len);
        return NULL;
    }

    curl_easy_setopt(curl, CURLOPT_URL, curl_url);
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, cmethod);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_SSLVERSION, (long)CURL_SSLVERSION_TLSv1_2);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, (long)(timeout_ms > 5000 ? 5000 : timeout_ms));
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, (long)timeout_ms);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "Tracer/1.0 (Native Blood; Audited libcurl)");
    if (hdrs) {
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
    }
    if (body_len > 0 && body) {
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, (const char *)body);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)body_len);
    }
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp->body);

    char errbuf[CURL_ERROR_SIZE];
    errbuf[0] = '\0';
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errbuf);

    CURLcode code = curl_easy_perform(curl);
    if (code != CURLE_OK) {
        const char *msg = errbuf[0] ? errbuf : curl_easy_strerror(code);
        copy_err(msg, err_buf, err_cap, err_len);
        free(resp->body.data);
        free(resp);
        resp = NULL;
    } else if (resp->body.overflowed) {
        copy_err("HTTP response exceeded 16 MiB limit", err_buf, err_cap, err_len);
        free(resp->body.data);
        free(resp);
        resp = NULL;
    } else {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &resp->status_code);
        double total_s = 0.0;
        if (curl_easy_getinfo(curl, CURLINFO_TOTAL_TIME, &total_s) == CURLE_OK && total_s >= 0.0) {
            resp->latency_ms = (uint64_t)(total_s * 1000.0 + 0.5);
        }
    }

    if (hdrs) curl_slist_free_all(hdrs);
    free(cmethod);
    free(curl_url);
    curl_easy_cleanup(curl);
    return resp;
}

int64_t tracer_curl_resp_status(void *resp_ptr) {
    if (!resp_ptr) return 0;
    return (int64_t)((TracerHttpResponse *)resp_ptr)->status_code;
}

uint64_t tracer_curl_resp_latency_ms(void *resp_ptr) {
    if (!resp_ptr) return 0;
    return ((TracerHttpResponse *)resp_ptr)->latency_ms;
}

uint64_t tracer_curl_resp_len(void *resp_ptr) {
    if (!resp_ptr) return 0;
    return (uint64_t)((TracerHttpResponse *)resp_ptr)->body.len;
}

uint64_t tracer_curl_resp_copy(void *resp_ptr, uint8_t *out, uint64_t cap) {
    if (!resp_ptr || !out || cap == 0) return 0;
    TracerHttpResponse *r = (TracerHttpResponse *)resp_ptr;
    uint64_t n = (uint64_t)r->body.len;
    if (n > cap) n = cap;
    if (n > 0 && r->body.data) memcpy(out, r->body.data, (size_t)n);
    return n;
}

void tracer_curl_resp_free(void *resp_ptr) {
    if (!resp_ptr) return;
    TracerHttpResponse *r = (TracerHttpResponse *)resp_ptr;
    free(r->body.data);
    free(r);
}

int32_t tracer_curl_version(uint8_t *out, uint64_t cap, uint64_t *out_len) {
    pthread_once(&g_curl_init_once, do_curl_global_init);
    const char *v = curl_version();
    if (!v) v = "unknown";
    size_t n = strlen(v);
    if (out_len) *out_len = (uint64_t)n;
    if (n > (size_t)cap) return 1;
    if (n > 0 && out) memcpy(out, v, n);
    return 0;
}
