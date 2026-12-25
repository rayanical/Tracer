#include "duckdb.h"

#include <inttypes.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__APPLE__)
#include <sys/resource.h>
#elif defined(__linux__)
#include <sys/resource.h>
#endif

typedef struct {
    duckdb_database db;
    duckdb_connection con;
} TracerDuckDb;

typedef struct {
    duckdb_prepared_statement stmt;
} TracerStmt;

// Column type codes shared with Blood (must match duckdb.ColKind)
// 0 = Null, 1 = Bool, 2 = Int64, 3 = UInt64, 4 = Double, 5 = Text, 6 = Date, 7 = Timestamp
typedef struct {
    char *name;
    int32_t kind;
    uint8_t *valid;     // 1 = non-null, 0 = null
    int64_t *i64_vals;  // for Bool/Int64/UInt64
    double *f64_vals;   // for Double/Int64/UInt64/Bool
    char **str_vals;    // formatted UTF-8 text (always populated lazily or eagerly)
    uint64_t len;
    uint64_t cap;
} TracerColumn;

typedef struct {
    TracerColumn *cols;
    uint64_t col_count;
    uint64_t row_count;
} TracerResult;

static void write_err(const char *msg, uint8_t *err_buf, uint64_t err_cap, uint64_t *err_len) {
    if (!err_len) return;
    if (!msg) {
        *err_len = 0;
        return;
    }
    size_t n = strlen(msg);
    if (err_buf && err_cap > 0) {
        size_t copy = n < (size_t)err_cap ? n : (size_t)err_cap;
        memcpy(err_buf, msg, copy);
        *err_len = (uint64_t)copy;
    } else {
        *err_len = 0;
    }
}

static char *dup_slice(const uint8_t *ptr, uint64_t len) {
    char *out = (char *)malloc((size_t)len + 1);
    if (!out) return NULL;
    if (len > 0 && ptr) memcpy(out, ptr, (size_t)len);
    out[len] = '\0';
    return out;
}

static char *dup_cstr(const char *s) {
    if (!s) s = "";
    size_t n = strlen(s);
    char *out = (char *)malloc(n + 1);
    if (!out) return NULL;
    memcpy(out, s, n + 1);
    return out;
}

static int32_t map_duckdb_type(duckdb_type t) {
    switch (t) {
        case DUCKDB_TYPE_BOOLEAN:
            return 1;
        case DUCKDB_TYPE_TINYINT:
        case DUCKDB_TYPE_SMALLINT:
        case DUCKDB_TYPE_INTEGER:
        case DUCKDB_TYPE_BIGINT:
            return 2;
        case DUCKDB_TYPE_UTINYINT:
        case DUCKDB_TYPE_USMALLINT:
        case DUCKDB_TYPE_UINTEGER:
        case DUCKDB_TYPE_UBIGINT:
            return 3;
        case DUCKDB_TYPE_FLOAT:
        case DUCKDB_TYPE_DOUBLE:
        case DUCKDB_TYPE_DECIMAL:
        case DUCKDB_TYPE_HUGEINT:
        case DUCKDB_TYPE_UHUGEINT:
            return 4;
        case DUCKDB_TYPE_DATE:
            return 6;
        case DUCKDB_TYPE_TIMESTAMP:
        case DUCKDB_TYPE_TIMESTAMP_S:
        case DUCKDB_TYPE_TIMESTAMP_MS:
        case DUCKDB_TYPE_TIMESTAMP_NS:
        case DUCKDB_TYPE_TIMESTAMP_TZ:
            return 7;
        default:
            return 5;
    }
}

static bool col_reserve(TracerColumn *c, uint64_t need) {
    if (need <= c->cap) return true;
    uint64_t ncap = c->cap == 0 ? 64 : c->cap * 2;
    while (ncap < need) ncap *= 2;
    uint8_t *nv = (uint8_t *)realloc(c->valid, (size_t)ncap * sizeof(uint8_t));
    int64_t *ni = (int64_t *)realloc(c->i64_vals, (size_t)ncap * sizeof(int64_t));
    double *nf = (double *)realloc(c->f64_vals, (size_t)ncap * sizeof(double));
    char **ns = (char **)realloc(c->str_vals, (size_t)ncap * sizeof(char *));
    if (!nv || !ni || !nf || !ns) {
        if (nv) c->valid = nv;
        if (ni) c->i64_vals = ni;
        if (nf) c->f64_vals = nf;
        if (ns) c->str_vals = ns;
        return false;
    }
    c->valid = nv;
    c->i64_vals = ni;
    c->f64_vals = nf;
    c->str_vals = ns;
    c->cap = ncap;
    return true;
}

static void format_double_clean(double v, char *buf, size_t cap) {
    if (isnan(v) || isinf(v)) {
        snprintf(buf, cap, "");
        return;
    }
    snprintf(buf, cap, "%.15g", v);
}

static int64_t safe_double_to_i64(double v) {
    if (isnan(v) || isinf(v)) return 0;
    if (v >= 9223372036854775808.0) return INT64_MAX;
    if (v < -9223372036854775808.0) return INT64_MIN;
    return (int64_t)v;
}

static void store_timestamp_micros(TracerColumn *col, uint64_t idx, int64_t micros) {
    duckdb_timestamp ts;
    ts.micros = micros;
    duckdb_timestamp_struct tss = duckdb_from_timestamp(ts);
    char tmp[128];
    col->i64_vals[idx] = micros;
    col->f64_vals[idx] = (double)micros;
    if (tss.time.hour == 0 && tss.time.min == 0 && tss.time.sec == 0 && tss.time.micros == 0) {
        snprintf(tmp, sizeof(tmp), "%04d-%02d-%02d",
                 (int)tss.date.year, (int)tss.date.month, (int)tss.date.day);
    } else {
        snprintf(tmp, sizeof(tmp), "%04d-%02d-%02dT%02d:%02d:%02d",
                 (int)tss.date.year, (int)tss.date.month, (int)tss.date.day,
                 (int)tss.time.hour, (int)tss.time.min, (int)tss.time.sec);
    }
    col->str_vals[idx] = dup_cstr(tmp);
}

static void free_result_internal(TracerResult *res) {
    if (!res) return;
    for (uint64_t c = 0; c < res->col_count; c++) {
        free(res->cols[c].name);
        if (res->cols[c].str_vals) {
            for (uint64_t r = 0; r < res->cols[c].len; r++) {
                free(res->cols[c].str_vals[r]);
            }
            free(res->cols[c].str_vals);
        }
        free(res->cols[c].valid);
        free(res->cols[c].i64_vals);
        free(res->cols[c].f64_vals);
    }
    free(res->cols);
    free(res);
}

static TracerResult *materialize_result(duckdb_result *raw) {
    idx_t ncols = duckdb_column_count(raw);
    TracerResult *res = (TracerResult *)calloc(1, sizeof(TracerResult));
    if (!res) return NULL;
    res->col_count = (uint64_t)ncols;
    if (ncols == 0) return res;

    res->cols = (TracerColumn *)calloc((size_t)ncols, sizeof(TracerColumn));
    if (!res->cols) {
        free(res);
        return NULL;
    }

    duckdb_type *raw_types = (duckdb_type *)calloc((size_t)ncols, sizeof(duckdb_type));
    uint8_t *dec_scales = (uint8_t *)calloc((size_t)ncols, sizeof(uint8_t));
    duckdb_type *dec_internal = (duckdb_type *)calloc((size_t)ncols, sizeof(duckdb_type));
    if (!raw_types || !dec_scales || !dec_internal) {
        free(raw_types);
        free(dec_scales);
        free(dec_internal);
        free_result_internal(res);
        return NULL;
    }

    for (idx_t c = 0; c < ncols; c++) {
        const char *cname = duckdb_column_name(raw, c);
        res->cols[c].name = dup_cstr(cname ? cname : "");
        duckdb_type ct = duckdb_column_type(raw, c);
        raw_types[c] = ct;
        res->cols[c].kind = map_duckdb_type(ct);
        if (ct == DUCKDB_TYPE_DECIMAL) {
            duckdb_logical_type lt = duckdb_column_logical_type(raw, c);
            dec_scales[c] = duckdb_decimal_scale(lt);
            dec_internal[c] = duckdb_decimal_internal_type(lt);
            duckdb_destroy_logical_type(&lt);
        }
    }

    uint64_t total_rows = 0;
    while (true) {
        duckdb_data_chunk chunk = duckdb_fetch_chunk(*raw);
        if (!chunk) break;
        idx_t nrows = duckdb_data_chunk_get_size(chunk);
        if (nrows == 0) {
            duckdb_destroy_data_chunk(&chunk);
            break;
        }
        for (idx_t c = 0; c < ncols; c++) {
            TracerColumn *col = &res->cols[c];
            if (!col_reserve(col, total_rows + (uint64_t)nrows)) {
                duckdb_destroy_data_chunk(&chunk);
                free(raw_types);
                free(dec_scales);
                free(dec_internal);
                free_result_internal(res);
                return NULL;
            }
            duckdb_vector vec = duckdb_data_chunk_get_vector(chunk, c);
            void *data = duckdb_vector_get_data(vec);
            uint64_t *validity = duckdb_vector_get_validity(vec);
            duckdb_type ct = raw_types[c];

            for (idx_t r = 0; r < nrows; r++) {
                uint64_t idx = total_rows + (uint64_t)r;
                bool ok = duckdb_validity_row_is_valid(validity, r);
                col->valid[idx] = ok ? 1 : 0;
                col->i64_vals[idx] = 0;
                col->f64_vals[idx] = 0.0;
                col->str_vals[idx] = NULL;
                if (!ok) continue;

                char tmp[128];
                switch (ct) {
                    case DUCKDB_TYPE_BOOLEAN: {
                        bool b = ((bool *)data)[r];
                        col->i64_vals[idx] = b ? 1 : 0;
                        col->f64_vals[idx] = b ? 1.0 : 0.0;
                        col->str_vals[idx] = dup_cstr(b ? "true" : "false");
                        break;
                    }
                    case DUCKDB_TYPE_TINYINT: {
                        int64_t v = ((int8_t *)data)[r];
                        col->i64_vals[idx] = v;
                        col->f64_vals[idx] = (double)v;
                        snprintf(tmp, sizeof(tmp), "%" PRId64, v);
                        col->str_vals[idx] = dup_cstr(tmp);
                        break;
                    }
                    case DUCKDB_TYPE_SMALLINT: {
                        int64_t v = ((int16_t *)data)[r];
                        col->i64_vals[idx] = v;
                        col->f64_vals[idx] = (double)v;
                        snprintf(tmp, sizeof(tmp), "%" PRId64, v);
                        col->str_vals[idx] = dup_cstr(tmp);
                        break;
                    }
                    case DUCKDB_TYPE_INTEGER: {
                        int64_t v = ((int32_t *)data)[r];
                        col->i64_vals[idx] = v;
                        col->f64_vals[idx] = (double)v;
                        snprintf(tmp, sizeof(tmp), "%" PRId64, v);
                        col->str_vals[idx] = dup_cstr(tmp);
                        break;
                    }
                    case DUCKDB_TYPE_BIGINT: {
                        int64_t v = ((int64_t *)data)[r];
                        col->i64_vals[idx] = v;
                        col->f64_vals[idx] = (double)v;
                        snprintf(tmp, sizeof(tmp), "%" PRId64, v);
                        col->str_vals[idx] = dup_cstr(tmp);
                        break;
                    }
                    case DUCKDB_TYPE_UTINYINT: {
                        uint64_t v = ((uint8_t *)data)[r];
                        col->i64_vals[idx] = (int64_t)v;
                        col->f64_vals[idx] = (double)v;
                        snprintf(tmp, sizeof(tmp), "%" PRIu64, v);
                        col->str_vals[idx] = dup_cstr(tmp);
                        break;
                    }
                    case DUCKDB_TYPE_USMALLINT: {
                        uint64_t v = ((uint16_t *)data)[r];
                        col->i64_vals[idx] = (int64_t)v;
                        col->f64_vals[idx] = (double)v;
                        snprintf(tmp, sizeof(tmp), "%" PRIu64, v);
                        col->str_vals[idx] = dup_cstr(tmp);
                        break;
                    }
                    case DUCKDB_TYPE_UINTEGER: {
                        uint64_t v = ((uint32_t *)data)[r];
                        col->i64_vals[idx] = (int64_t)v;
                        col->f64_vals[idx] = (double)v;
                        snprintf(tmp, sizeof(tmp), "%" PRIu64, v);
                        col->str_vals[idx] = dup_cstr(tmp);
                        break;
                    }
                    case DUCKDB_TYPE_UBIGINT: {
                        uint64_t v = ((uint64_t *)data)[r];
                        col->i64_vals[idx] = v > (uint64_t)INT64_MAX ? INT64_MAX : (int64_t)v;
                        col->f64_vals[idx] = (double)v;
                        snprintf(tmp, sizeof(tmp), "%" PRIu64, v);
                        col->str_vals[idx] = dup_cstr(tmp);
                        break;
                    }
                    case DUCKDB_TYPE_FLOAT: {
                        double v = (double)((float *)data)[r];
                        if (isnan(v) || isinf(v)) {
                            col->valid[idx] = 0;
                        } else {
                            col->f64_vals[idx] = v;
                            col->i64_vals[idx] = safe_double_to_i64(v);
                            format_double_clean(v, tmp, sizeof(tmp));
                            col->str_vals[idx] = dup_cstr(tmp);
                        }
                        break;
                    }
                    case DUCKDB_TYPE_DOUBLE: {
                        double v = ((double *)data)[r];
                        if (isnan(v) || isinf(v)) {
                            col->valid[idx] = 0;
                        } else {
                            col->f64_vals[idx] = v;
                            col->i64_vals[idx] = safe_double_to_i64(v);
                            format_double_clean(v, tmp, sizeof(tmp));
                            col->str_vals[idx] = dup_cstr(tmp);
                        }
                        break;
                    }
                    case DUCKDB_TYPE_HUGEINT: {
                        duckdb_hugeint h = ((duckdb_hugeint *)data)[r];
                        double v = duckdb_hugeint_to_double(h);
                        if (isnan(v) || isinf(v)) {
                            col->valid[idx] = 0;
                        } else {
                            col->f64_vals[idx] = v;
                            col->i64_vals[idx] = safe_double_to_i64(v);
                            format_double_clean(v, tmp, sizeof(tmp));
                            col->str_vals[idx] = dup_cstr(tmp);
                        }
                        break;
                    }
                    case DUCKDB_TYPE_UHUGEINT: {
                        duckdb_uhugeint h = ((duckdb_uhugeint *)data)[r];
                        double v = duckdb_uhugeint_to_double(h);
                        if (isnan(v) || isinf(v)) {
                            col->valid[idx] = 0;
                        } else {
                            col->f64_vals[idx] = v;
                            col->i64_vals[idx] = safe_double_to_i64(v);
                            format_double_clean(v, tmp, sizeof(tmp));
                            col->str_vals[idx] = dup_cstr(tmp);
                        }
                        break;
                    }
                    case DUCKDB_TYPE_DECIMAL: {
                        double scale = pow(10.0, (double)dec_scales[c]);
                        double v = 0.0;
                        switch (dec_internal[c]) {
                            case DUCKDB_TYPE_SMALLINT:
                                v = (double)((int16_t *)data)[r] / scale;
                                break;
                            case DUCKDB_TYPE_INTEGER:
                                v = (double)((int32_t *)data)[r] / scale;
                                break;
                            case DUCKDB_TYPE_BIGINT:
                                v = (double)((int64_t *)data)[r] / scale;
                                break;
                            case DUCKDB_TYPE_HUGEINT:
                                v = duckdb_hugeint_to_double(((duckdb_hugeint *)data)[r]) / scale;
                                break;
                            default:
                                v = 0.0;
                                break;
                        }
                        if (isnan(v) || isinf(v)) {
                            col->valid[idx] = 0;
                        } else {
                            col->f64_vals[idx] = v;
                            col->i64_vals[idx] = safe_double_to_i64(v);
                            format_double_clean(v, tmp, sizeof(tmp));
                            col->str_vals[idx] = dup_cstr(tmp);
                        }
                        break;
                    }
                    case DUCKDB_TYPE_DATE: {
                        duckdb_date d = ((duckdb_date *)data)[r];
                        duckdb_date_struct ds = duckdb_from_date(d);
                        col->i64_vals[idx] = (int64_t)d.days;
                        col->f64_vals[idx] = (double)d.days;
                        snprintf(tmp, sizeof(tmp), "%04d-%02d-%02d", (int)ds.year, (int)ds.month, (int)ds.day);
                        col->str_vals[idx] = dup_cstr(tmp);
                        break;
                    }
                    case DUCKDB_TYPE_TIMESTAMP:
                    case DUCKDB_TYPE_TIMESTAMP_TZ: {
                        duckdb_timestamp ts = ((duckdb_timestamp *)data)[r];
                        store_timestamp_micros(col, idx, ts.micros);
                        break;
                    }
                    case DUCKDB_TYPE_TIMESTAMP_S: {
                        duckdb_timestamp_s ts = ((duckdb_timestamp_s *)data)[r];
                        if (!duckdb_is_finite_timestamp_s(ts) ||
                            ts.seconds > INT64_MAX / 1000000LL ||
                            ts.seconds < INT64_MIN / 1000000LL) {
                            col->valid[idx] = 0;
                        } else {
                            store_timestamp_micros(col, idx, ts.seconds * 1000000LL);
                        }
                        break;
                    }
                    case DUCKDB_TYPE_TIMESTAMP_MS: {
                        duckdb_timestamp_ms ts = ((duckdb_timestamp_ms *)data)[r];
                        if (!duckdb_is_finite_timestamp_ms(ts) ||
                            ts.millis > INT64_MAX / 1000LL ||
                            ts.millis < INT64_MIN / 1000LL) {
                            col->valid[idx] = 0;
                        } else {
                            store_timestamp_micros(col, idx, ts.millis * 1000LL);
                        }
                        break;
                    }
                    case DUCKDB_TYPE_TIMESTAMP_NS: {
                        duckdb_timestamp_ns ts = ((duckdb_timestamp_ns *)data)[r];
                        if (!duckdb_is_finite_timestamp_ns(ts)) {
                            col->valid[idx] = 0;
                        } else {
                            int64_t micros = ts.nanos / 1000LL;
                            if (ts.nanos < 0 && (ts.nanos % 1000LL) != 0) micros -= 1;
                            store_timestamp_micros(col, idx, micros);
                        }
                        break;
                    }
                    case DUCKDB_TYPE_VARCHAR: {
                        duckdb_string_t *sptr = &((duckdb_string_t *)data)[r];
                        uint32_t slen = duckdb_string_t_length(*sptr);
                        const char *sdata = duckdb_string_t_data(sptr);
                        char *copy = (char *)malloc((size_t)slen + 1);
                        if (copy) {
                            if (slen > 0 && sdata) memcpy(copy, sdata, slen);
                            copy[slen] = '\0';
                        }
                        col->str_vals[idx] = copy;
                        break;
                    }
                    default: {
                        col->str_vals[idx] = dup_cstr("");
                        break;
                    }
                }
            }
            col->len = total_rows + (uint64_t)nrows;
        }
        total_rows += (uint64_t)nrows;
        duckdb_destroy_data_chunk(&chunk);
    }

    res->row_count = total_rows;
    free(raw_types);
    free(dec_scales);
    free(dec_internal);
    return res;
}

void *tracer_duckdb_open(
    const uint8_t *path, uint64_t path_len,
    const uint8_t *mem_limit, uint64_t mem_limit_len,
    uint64_t threads,
    const uint8_t *spill_dir, uint64_t spill_dir_len,
    uint8_t *err_buf, uint64_t err_cap, uint64_t *err_len
) {
    if (err_len) *err_len = 0;
    duckdb_config cfg = NULL;
    if (duckdb_create_config(&cfg) == DuckDBError) {
        write_err("duckdb_create_config failed", err_buf, err_cap, err_len);
        return NULL;
    }

    if (mem_limit_len > 0) {
        char *ml = dup_slice(mem_limit, mem_limit_len);
        if (ml) {
            duckdb_set_config(cfg, "memory_limit", ml);
            free(ml);
        }
    }
    if (threads > 0) {
        char tbuf[32];
        snprintf(tbuf, sizeof(tbuf), "%" PRIu64, threads);
        duckdb_set_config(cfg, "threads", tbuf);
    }
    if (spill_dir_len > 0) {
        char *sd = dup_slice(spill_dir, spill_dir_len);
        if (sd) {
            duckdb_set_config(cfg, "temp_directory", sd);
            free(sd);
        }
    }
    duckdb_set_config(cfg, "preserve_insertion_order", "true");

    char *cpath = NULL;
    if (path_len > 0) {
        cpath = dup_slice(path, path_len);
    }

    TracerDuckDb *handle = (TracerDuckDb *)calloc(1, sizeof(TracerDuckDb));
    if (!handle) {
        free(cpath);
        duckdb_destroy_config(&cfg);
        write_err("out of memory", err_buf, err_cap, err_len);
        return NULL;
    }

    char *open_err = NULL;
    duckdb_state st = duckdb_open_ext(cpath, &handle->db, cfg, &open_err);
    duckdb_destroy_config(&cfg);
    free(cpath);

    if (st == DuckDBError) {
        write_err(open_err ? open_err : "duckdb_open_ext failed", err_buf, err_cap, err_len);
        if (open_err) duckdb_free(open_err);
        free(handle);
        return NULL;
    }

    if (duckdb_connect(handle->db, &handle->con) == DuckDBError) {
        write_err("duckdb_connect failed", err_buf, err_cap, err_len);
        duckdb_close(&handle->db);
        free(handle);
        return NULL;
    }

    return handle;
}

void tracer_duckdb_close(void *handle_ptr) {
    if (!handle_ptr) return;
    TracerDuckDb *h = (TracerDuckDb *)handle_ptr;
    if (h->con) duckdb_disconnect(&h->con);
    if (h->db) duckdb_close(&h->db);
    free(h);
}

int32_t tracer_duckdb_exec(
    void *handle_ptr,
    const uint8_t *sql, uint64_t sql_len,
    uint8_t *err_buf, uint64_t err_cap, uint64_t *err_len
) {
    if (err_len) *err_len = 0;
    if (!handle_ptr) {
        write_err("null database handle", err_buf, err_cap, err_len);
        return -1;
    }
    TracerDuckDb *h = (TracerDuckDb *)handle_ptr;
    char *csql = dup_slice(sql, sql_len);
    if (!csql) {
        write_err("out of memory", err_buf, err_cap, err_len);
        return -1;
    }
    duckdb_result raw;
    duckdb_state st = duckdb_query(h->con, csql, &raw);
    free(csql);
    if (st == DuckDBError) {
        const char *e = duckdb_result_error(&raw);
        write_err(e ? e : "duckdb_query failed", err_buf, err_cap, err_len);
        duckdb_destroy_result(&raw);
        return -1;
    }
    duckdb_destroy_result(&raw);
    return 0;
}

void *tracer_duckdb_query(
    void *handle_ptr,
    const uint8_t *sql, uint64_t sql_len,
    uint8_t *err_buf, uint64_t err_cap, uint64_t *err_len
) {
    if (err_len) *err_len = 0;
    if (!handle_ptr) {
        write_err("null database handle", err_buf, err_cap, err_len);
        return NULL;
    }
    TracerDuckDb *h = (TracerDuckDb *)handle_ptr;
    char *csql = dup_slice(sql, sql_len);
    if (!csql) {
        write_err("out of memory", err_buf, err_cap, err_len);
        return NULL;
    }
    duckdb_result raw;
    duckdb_state st = duckdb_query(h->con, csql, &raw);
    free(csql);
    if (st == DuckDBError) {
        const char *e = duckdb_result_error(&raw);
        write_err(e ? e : "duckdb_query failed", err_buf, err_cap, err_len);
        duckdb_destroy_result(&raw);
        return NULL;
    }
    TracerResult *res = materialize_result(&raw);
    duckdb_destroy_result(&raw);
    if (!res) {
        write_err("failed to materialize query result", err_buf, err_cap, err_len);
    }
    return res;
}

void *tracer_duckdb_prepare(
    void *handle_ptr,
    const uint8_t *sql, uint64_t sql_len,
    uint8_t *err_buf, uint64_t err_cap, uint64_t *err_len
) {
    if (err_len) *err_len = 0;
    if (!handle_ptr) {
        write_err("null database handle", err_buf, err_cap, err_len);
        return NULL;
    }
    TracerDuckDb *h = (TracerDuckDb *)handle_ptr;
    char *csql = dup_slice(sql, sql_len);
    if (!csql) {
        write_err("out of memory", err_buf, err_cap, err_len);
        return NULL;
    }
    TracerStmt *st_wrap = (TracerStmt *)calloc(1, sizeof(TracerStmt));
    if (!st_wrap) {
        free(csql);
        write_err("out of memory", err_buf, err_cap, err_len);
        return NULL;
    }
    duckdb_state st = duckdb_prepare(h->con, csql, &st_wrap->stmt);
    free(csql);
    if (st == DuckDBError) {
        const char *e = duckdb_prepare_error(st_wrap->stmt);
        write_err(e ? e : "duckdb_prepare failed", err_buf, err_cap, err_len);
        duckdb_destroy_prepare(&st_wrap->stmt);
        free(st_wrap);
        return NULL;
    }
    return st_wrap;
}

int32_t tracer_duckdb_bind_str(void *stmt_ptr, uint64_t param_idx, const uint8_t *val, uint64_t val_len) {
    if (!stmt_ptr) return -1;
    TracerStmt *s = (TracerStmt *)stmt_ptr;
    return duckdb_bind_varchar_length(s->stmt, (idx_t)param_idx, (const char *)val, (idx_t)val_len) == DuckDBSuccess ? 0 : -1;
}

int32_t tracer_duckdb_bind_i64(void *stmt_ptr, uint64_t param_idx, int64_t val) {
    if (!stmt_ptr) return -1;
    TracerStmt *s = (TracerStmt *)stmt_ptr;
    return duckdb_bind_int64(s->stmt, (idx_t)param_idx, val) == DuckDBSuccess ? 0 : -1;
}

int32_t tracer_duckdb_bind_f64(void *stmt_ptr, uint64_t param_idx, double val) {
    if (!stmt_ptr) return -1;
    TracerStmt *s = (TracerStmt *)stmt_ptr;
    return duckdb_bind_double(s->stmt, (idx_t)param_idx, val) == DuckDBSuccess ? 0 : -1;
}

int32_t tracer_duckdb_bind_null(void *stmt_ptr, uint64_t param_idx) {
    if (!stmt_ptr) return -1;
    TracerStmt *s = (TracerStmt *)stmt_ptr;
    return duckdb_bind_null(s->stmt, (idx_t)param_idx) == DuckDBSuccess ? 0 : -1;
}

void *tracer_duckdb_exec_prepared(
    void *stmt_ptr,
    uint8_t *err_buf, uint64_t err_cap, uint64_t *err_len
) {
    if (err_len) *err_len = 0;
    if (!stmt_ptr) {
        write_err("null prepared statement", err_buf, err_cap, err_len);
        return NULL;
    }
    TracerStmt *s = (TracerStmt *)stmt_ptr;
    duckdb_result raw;
    if (duckdb_execute_prepared(s->stmt, &raw) == DuckDBError) {
        const char *e = duckdb_result_error(&raw);
        write_err(e ? e : "duckdb_execute_prepared failed", err_buf, err_cap, err_len);
        duckdb_destroy_result(&raw);
        return NULL;
    }
    TracerResult *res = materialize_result(&raw);
    duckdb_destroy_result(&raw);
    if (!res) {
        write_err("failed to materialize prepared result", err_buf, err_cap, err_len);
    }
    return res;
}

void tracer_duckdb_destroy_stmt(void *stmt_ptr) {
    if (!stmt_ptr) return;
    TracerStmt *s = (TracerStmt *)stmt_ptr;
    if (s->stmt) duckdb_destroy_prepare(&s->stmt);
    free(s);
}

uint64_t tracer_duckdb_res_col_count(void *res_ptr) {
    if (!res_ptr) return 0;
    return ((TracerResult *)res_ptr)->col_count;
}

uint64_t tracer_duckdb_res_row_count(void *res_ptr) {
    if (!res_ptr) return 0;
    return ((TracerResult *)res_ptr)->row_count;
}

int32_t tracer_duckdb_res_col_name(void *res_ptr, uint64_t col, uint8_t *out, uint64_t out_cap, uint64_t *out_len) {
    if (out_len) *out_len = 0;
    if (!res_ptr) return -1;
    TracerResult *res = (TracerResult *)res_ptr;
    if (col >= res->col_count) return -1;
    const char *name = res->cols[col].name ? res->cols[col].name : "";
    size_t n = strlen(name);
    if (out_len) *out_len = (uint64_t)n;
    if (n > (size_t)out_cap) return 1;
    if (n > 0 && out) memcpy(out, name, n);
    return 0;
}

int32_t tracer_duckdb_res_col_type(void *res_ptr, uint64_t col) {
    if (!res_ptr) return 0;
    TracerResult *res = (TracerResult *)res_ptr;
    if (col >= res->col_count) return 0;
    return res->cols[col].kind;
}

int32_t tracer_duckdb_res_cell_is_null(void *res_ptr, uint64_t col, uint64_t row) {
    if (!res_ptr) return 1;
    TracerResult *res = (TracerResult *)res_ptr;
    if (col >= res->col_count || row >= res->row_count) return 1;
    return res->cols[col].valid[row] ? 0 : 1;
}

int64_t tracer_duckdb_res_cell_i64(void *res_ptr, uint64_t col, uint64_t row) {
    if (!res_ptr) return 0;
    TracerResult *res = (TracerResult *)res_ptr;
    if (col >= res->col_count || row >= res->row_count) return 0;
    if (!res->cols[col].valid[row]) return 0;
    return res->cols[col].i64_vals[row];
}

double tracer_duckdb_res_cell_f64(void *res_ptr, uint64_t col, uint64_t row) {
    if (!res_ptr) return 0.0;
    TracerResult *res = (TracerResult *)res_ptr;
    if (col >= res->col_count || row >= res->row_count) return 0.0;
    if (!res->cols[col].valid[row]) return 0.0;
    return res->cols[col].f64_vals[row];
}

int32_t tracer_duckdb_res_cell_str(void *res_ptr, uint64_t col, uint64_t row, uint8_t *out, uint64_t out_cap, uint64_t *out_len) {
    if (out_len) *out_len = 0;
    if (!res_ptr) return -1;
    TracerResult *res = (TracerResult *)res_ptr;
    if (col >= res->col_count || row >= res->row_count) return -1;
    if (!res->cols[col].valid[row]) return 0;
    const char *s = res->cols[col].str_vals[row];
    if (!s) s = "";
    size_t n = strlen(s);
    if (out_len) *out_len = (uint64_t)n;
    if (n > (size_t)out_cap) return 1;
    if (n > 0 && out) memcpy(out, s, n);
    return 0;
}

uint64_t tracer_duckdb_res_copy_f64_col(void *res_ptr, uint64_t col, double *out_vals, uint64_t vals_cap, uint8_t *out_valid, uint64_t valid_cap) {
    if (!res_ptr) return 0;
    TracerResult *res = (TracerResult *)res_ptr;
    if (col >= res->col_count) return 0;
    uint64_t n = res->row_count;
    if (n > vals_cap) n = vals_cap;
    if (n > valid_cap) n = valid_cap;
    if (n > 0) {
        memcpy(out_vals, res->cols[col].f64_vals, (size_t)n * sizeof(double));
        memcpy(out_valid, res->cols[col].valid, (size_t)n * sizeof(uint8_t));
    }
    return n;
}

void tracer_duckdb_res_free(void *res_ptr) {
    free_result_internal((TracerResult *)res_ptr);
}

int32_t tracer_duckdb_version(uint8_t *out, uint64_t out_cap, uint64_t *out_len) {
    const char *v = duckdb_library_version();
    if (!v) v = "unknown";
    size_t n = strlen(v);
    if (out_len) *out_len = (uint64_t)n;
    if (n > (size_t)out_cap) return 1;
    if (n > 0 && out) memcpy(out, v, n);
    return 0;
}

uint64_t tracer_duckdb_peak_rss_bytes(void) {
#if defined(__APPLE__)
    struct rusage ru;
    if (getrusage(RUSAGE_SELF, &ru) == 0) {
        return (uint64_t)ru.ru_maxrss; // macOS returns bytes
    }
#elif defined(__linux__)
    struct rusage ru;
    if (getrusage(RUSAGE_SELF, &ru) == 0) {
        return (uint64_t)ru.ru_maxrss * 1024ULL; // Linux returns KiB
    }
#endif
    return 0;
}
