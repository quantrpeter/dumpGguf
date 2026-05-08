#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GGUF_MAGIC "GGUF"

typedef enum gguf_type {
    GGUF_TYPE_UINT8   = 0,
    GGUF_TYPE_INT8    = 1,
    GGUF_TYPE_UINT16  = 2,
    GGUF_TYPE_INT16   = 3,
    GGUF_TYPE_UINT32  = 4,
    GGUF_TYPE_INT32   = 5,
    GGUF_TYPE_FLOAT32 = 6,
    GGUF_TYPE_BOOL    = 7,
    GGUF_TYPE_STRING  = 8,
    GGUF_TYPE_ARRAY   = 9,
    GGUF_TYPE_UINT64  = 10,
    GGUF_TYPE_INT64   = 11,
    GGUF_TYPE_FLOAT64 = 12
} gguf_type;

static const char *gguf_type_name(gguf_type t) {
    switch (t) {
        case GGUF_TYPE_UINT8: return "UINT8";
        case GGUF_TYPE_INT8: return "INT8";
        case GGUF_TYPE_UINT16: return "UINT16";
        case GGUF_TYPE_INT16: return "INT16";
        case GGUF_TYPE_UINT32: return "UINT32";
        case GGUF_TYPE_INT32: return "INT32";
        case GGUF_TYPE_FLOAT32: return "FLOAT32";
        case GGUF_TYPE_BOOL: return "BOOL";
        case GGUF_TYPE_STRING: return "STRING";
        case GGUF_TYPE_ARRAY: return "ARRAY";
        case GGUF_TYPE_UINT64: return "UINT64";
        case GGUF_TYPE_INT64: return "INT64";
        case GGUF_TYPE_FLOAT64: return "FLOAT64";
        default: return "UNKNOWN";
    }
}

static bool read_exact(FILE *f, void *buf, size_t n) {
    return fread(buf, 1, n, f) == n;
}

static bool read_u8(FILE *f, uint8_t *v) {
    return read_exact(f, v, sizeof(*v));
}

static bool read_u16_le(FILE *f, uint16_t *v) {
    uint8_t b[2];
    if (!read_exact(f, b, sizeof(b))) {
        return false;
    }
    *v = (uint16_t)(b[0] | ((uint16_t)b[1] << 8));
    return true;
}

static bool read_u32_le(FILE *f, uint32_t *v) {
    uint8_t b[4];
    if (!read_exact(f, b, sizeof(b))) {
        return false;
    }
    *v = (uint32_t)b[0]
       | ((uint32_t)b[1] << 8)
       | ((uint32_t)b[2] << 16)
       | ((uint32_t)b[3] << 24);
    return true;
}

static bool read_u64_le(FILE *f, uint64_t *v) {
    uint8_t b[8];
    if (!read_exact(f, b, sizeof(b))) {
        return false;
    }
    *v = (uint64_t)b[0]
       | ((uint64_t)b[1] << 8)
       | ((uint64_t)b[2] << 16)
       | ((uint64_t)b[3] << 24)
       | ((uint64_t)b[4] << 32)
       | ((uint64_t)b[5] << 40)
       | ((uint64_t)b[6] << 48)
       | ((uint64_t)b[7] << 56);
    return true;
}

static bool read_i8(FILE *f, int8_t *v) {
    return read_exact(f, v, sizeof(*v));
}

static bool read_i16_le(FILE *f, int16_t *v) {
    uint16_t tmp;
    if (!read_u16_le(f, &tmp)) {
        return false;
    }
    *v = (int16_t)tmp;
    return true;
}

static bool read_i32_le(FILE *f, int32_t *v) {
    uint32_t tmp;
    if (!read_u32_le(f, &tmp)) {
        return false;
    }
    *v = (int32_t)tmp;
    return true;
}

static bool read_i64_le(FILE *f, int64_t *v) {
    uint64_t tmp;
    if (!read_u64_le(f, &tmp)) {
        return false;
    }
    *v = (int64_t)tmp;
    return true;
}

static bool read_f32_le(FILE *f, float *v) {
    uint32_t bits;
    if (!read_u32_le(f, &bits)) {
        return false;
    }
    memcpy(v, &bits, sizeof(bits));
    return true;
}

static bool read_f64_le(FILE *f, double *v) {
    uint64_t bits;
    if (!read_u64_le(f, &bits)) {
        return false;
    }
    memcpy(v, &bits, sizeof(bits));
    return true;
}

static bool skip_bytes(FILE *f, uint64_t n) {
    if (n == 0) {
        return true;
    }

    long curr = ftell(f);
    if (curr >= 0) {
        if (n > (uint64_t)LONG_MAX) {
            return false;
        }
        if (fseek(f, (long)n, SEEK_CUR) == 0) {
            return true;
        }
        clearerr(f);
    }

    char buffer[4096];
    uint64_t remaining = n;
    while (remaining > 0) {
        size_t chunk = remaining > sizeof(buffer) ? sizeof(buffer) : (size_t)remaining;
        if (!read_exact(f, buffer, chunk)) {
            return false;
        }
        remaining -= (uint64_t)chunk;
    }
    return true;
}

static bool read_gguf_string(FILE *f, char **out) {
    uint64_t len;
    if (!read_u64_le(f, &len)) {
        return false;
    }

    if (len > SIZE_MAX - 1) {
        return false;
    }

    char *s = (char *)malloc((size_t)len + 1);
    if (s == NULL) {
        return false;
    }

    if (len > 0 && !read_exact(f, s, (size_t)len)) {
        free(s);
        return false;
    }

    s[len] = '\0';
    *out = s;
    return true;
}

static bool skip_value_by_type(FILE *f, gguf_type t);

static bool skip_array(FILE *f) {
    uint32_t raw_elem_type;
    uint64_t n;

    if (!read_u32_le(f, &raw_elem_type) || !read_u64_le(f, &n)) {
        return false;
    }

    gguf_type elem_type = (gguf_type)raw_elem_type;
    if (elem_type == GGUF_TYPE_ARRAY) {
        return false;
    }

    for (uint64_t i = 0; i < n; i++) {
        if (!skip_value_by_type(f, elem_type)) {
            return false;
        }
    }

    return true;
}

static bool skip_value_by_type(FILE *f, gguf_type t) {
    switch (t) {
        case GGUF_TYPE_UINT8:
        case GGUF_TYPE_INT8:
        case GGUF_TYPE_BOOL:
            return skip_bytes(f, 1);
        case GGUF_TYPE_UINT16:
        case GGUF_TYPE_INT16:
            return skip_bytes(f, 2);
        case GGUF_TYPE_UINT32:
        case GGUF_TYPE_INT32:
        case GGUF_TYPE_FLOAT32:
            return skip_bytes(f, 4);
        case GGUF_TYPE_UINT64:
        case GGUF_TYPE_INT64:
        case GGUF_TYPE_FLOAT64:
            return skip_bytes(f, 8);
        case GGUF_TYPE_STRING: {
            uint64_t len;
            if (!read_u64_le(f, &len)) {
                return false;
            }
            return skip_bytes(f, len);
        }
        case GGUF_TYPE_ARRAY:
            return skip_array(f);
        default:
            return false;
    }
}

static void print_scalar_value(FILE *f, gguf_type t) {
    switch (t) {
        case GGUF_TYPE_UINT8: {
            uint8_t v;
            if (read_u8(f, &v)) {
                printf("%" PRIu8, v);
            } else {
                printf("<read error>");
            }
            break;
        }
        case GGUF_TYPE_INT8: {
            int8_t v;
            if (read_i8(f, &v)) {
                printf("%" PRId8, v);
            } else {
                printf("<read error>");
            }
            break;
        }
        case GGUF_TYPE_UINT16: {
            uint16_t v;
            if (read_u16_le(f, &v)) {
                printf("%" PRIu16, v);
            } else {
                printf("<read error>");
            }
            break;
        }
        case GGUF_TYPE_INT16: {
            int16_t v;
            if (read_i16_le(f, &v)) {
                printf("%" PRId16, v);
            } else {
                printf("<read error>");
            }
            break;
        }
        case GGUF_TYPE_UINT32: {
            uint32_t v;
            if (read_u32_le(f, &v)) {
                printf("%" PRIu32, v);
            } else {
                printf("<read error>");
            }
            break;
        }
        case GGUF_TYPE_INT32: {
            int32_t v;
            if (read_i32_le(f, &v)) {
                printf("%" PRId32, v);
            } else {
                printf("<read error>");
            }
            break;
        }
        case GGUF_TYPE_UINT64: {
            uint64_t v;
            if (read_u64_le(f, &v)) {
                printf("%" PRIu64, v);
            } else {
                printf("<read error>");
            }
            break;
        }
        case GGUF_TYPE_INT64: {
            int64_t v;
            if (read_i64_le(f, &v)) {
                printf("%" PRId64, v);
            } else {
                printf("<read error>");
            }
            break;
        }
        case GGUF_TYPE_FLOAT32: {
            float v;
            if (read_f32_le(f, &v)) {
                printf("%g", v);
            } else {
                printf("<read error>");
            }
            break;
        }
        case GGUF_TYPE_FLOAT64: {
            double v;
            if (read_f64_le(f, &v)) {
                printf("%g", v);
            } else {
                printf("<read error>");
            }
            break;
        }
        case GGUF_TYPE_BOOL: {
            uint8_t b;
            if (read_u8(f, &b)) {
                printf("%s", b ? "true" : "false");
            } else {
                printf("<read error>");
            }
            break;
        }
        case GGUF_TYPE_STRING: {
            char *s = NULL;
            if (read_gguf_string(f, &s)) {
                printf("\"%s\"", s);
                free(s);
            } else {
                printf("<read error>");
            }
            break;
        }
        default:
            printf("<unsupported>");
            break;
    }
}

static bool print_array_value(FILE *f) {
    uint32_t raw_elem_type;
    uint64_t n;

    if (!read_u32_le(f, &raw_elem_type) || !read_u64_le(f, &n)) {
        return false;
    }

    gguf_type elem_type = (gguf_type)raw_elem_type;
    printf("[%s x %" PRIu64 "] ", gguf_type_name(elem_type), n);

    if (elem_type == GGUF_TYPE_ARRAY) {
        printf("<nested arrays unsupported>");
        return false;
    }

    uint64_t to_show = n < 8 ? n : 8;
    printf("{");
    for (uint64_t i = 0; i < to_show; i++) {
        if (i > 0) {
            printf(", ");
        }
        print_scalar_value(f, elem_type);
    }

    for (uint64_t i = to_show; i < n; i++) {
        if (!skip_value_by_type(f, elem_type)) {
            return false;
        }
    }

    if (n > to_show) {
        printf(", ...");
    }
    printf("}");
    return true;
}

static const char *ggml_type_name(uint32_t t) {
    switch (t) {
        case 0: return "F32";
        case 1: return "F16";
        case 2: return "Q4_0";
        case 3: return "Q4_1";
        case 6: return "Q5_0";
        case 7: return "Q5_1";
        case 8: return "Q8_0";
        case 9: return "Q8_1";
        case 10: return "Q2_K";
        case 11: return "Q3_K";
        case 12: return "Q4_K";
        case 13: return "Q5_K";
        case 14: return "Q6_K";
        case 15: return "Q8_K";
        case 16: return "IQ2_XXS";
        case 17: return "IQ2_XS";
        case 18: return "IQ3_XXS";
        case 19: return "IQ1_S";
        case 20: return "IQ4_NL";
        case 21: return "IQ3_S";
        case 22: return "IQ2_S";
        case 23: return "IQ4_XS";
        case 24: return "I8";
        case 25: return "I16";
        case 26: return "I32";
        case 27: return "I64";
        case 28: return "F64";
        case 29: return "IQ1_M";
        case 30: return "BF16";
        case 31: return "Q4_0_4_4";
        case 32: return "Q4_0_4_8";
        case 33: return "Q4_0_8_8";
        case 34: return "TQ1_0";
        case 35: return "TQ2_0";
        default: return "UNKNOWN";
    }
}

int main(int argc, char **argv) {
    const char *path = (argc >= 2) ? argv[1] : "R1-Distill-1.5B.gguf";

    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        fprintf(stderr, "Failed to open '%s': %s\n", path, strerror(errno));
        return 1;
    }

    if (fseek(f, 0, SEEK_END) != 0) {
        fprintf(stderr, "Failed to seek file end\n");
        fclose(f);
        return 1;
    }
    long file_size = ftell(f);
    if (file_size < 0 || fseek(f, 0, SEEK_SET) != 0) {
        fprintf(stderr, "Failed to determine file size\n");
        fclose(f);
        return 1;
    }

    char magic[4];
    uint32_t version;
    uint64_t tensor_count;
    uint64_t kv_count;

    if (!read_exact(f, magic, sizeof(magic)) ||
        !read_u32_le(f, &version) ||
        !read_u64_le(f, &tensor_count) ||
        !read_u64_le(f, &kv_count)) {
        fprintf(stderr, "Failed to read GGUF header\n");
        fclose(f);
        return 1;
    }

    if (memcmp(magic, GGUF_MAGIC, 4) != 0) {
        fprintf(stderr, "Not a GGUF file (magic mismatch)\n");
        fclose(f);
        return 1;
    }

    printf("GGUF file: %s\n", path);
    printf("File size: %ld bytes\n", file_size);
    printf("Version: %" PRIu32 "\n", version);
    printf("KV pairs: %" PRIu64 "\n", kv_count);
    printf("Tensors : %" PRIu64 "\n\n", tensor_count);

    printf("== Key/Value Metadata ==\n");
    for (uint64_t i = 0; i < kv_count; i++) {
        char *key = NULL;
        uint32_t raw_type;

        if (!read_gguf_string(f, &key) || !read_u32_le(f, &raw_type)) {
            fprintf(stderr, "Failed while reading KV entry %" PRIu64 "\n", i);
            fclose(f);
            free(key);
            return 1;
        }

        gguf_type t = (gguf_type)raw_type;
        printf("[%" PRIu64 "] %s (%s) = ", i, key, gguf_type_name(t));

        if (t == GGUF_TYPE_ARRAY) {
            if (!print_array_value(f)) {
                fprintf(stderr, "\nFailed while reading array value for key '%s'\n", key);
                free(key);
                fclose(f);
                return 1;
            }
        } else {
            print_scalar_value(f, t);
            if (ferror(f)) {
                fprintf(stderr, "\nFailed while reading value for key '%s'\n", key);
                free(key);
                fclose(f);
                return 1;
            }
        }

        printf("\n");
        free(key);
    }

    printf("\n== Tensor Info ==\n");
    for (uint64_t i = 0; i < tensor_count; i++) {
        char *name = NULL;
        uint32_t n_dims;
        uint64_t dims[8];
        uint32_t ggml_type;
        uint64_t offset;

        if (!read_gguf_string(f, &name) ||
            !read_u32_le(f, &n_dims) ||
            n_dims > 8) {
            fprintf(stderr, "Failed while reading tensor header %" PRIu64 "\n", i);
            free(name);
            fclose(f);
            return 1;
        }

        for (uint32_t d = 0; d < n_dims; d++) {
            if (!read_u64_le(f, &dims[d])) {
                fprintf(stderr, "Failed while reading dimensions for tensor '%s'\n", name);
                free(name);
                fclose(f);
                return 1;
            }
        }

        if (!read_u32_le(f, &ggml_type) || !read_u64_le(f, &offset)) {
            fprintf(stderr, "Failed while reading tensor body for '%s'\n", name);
            free(name);
            fclose(f);
            return 1;
        }

        printf("[%" PRIu64 "] %s\n", i, name);
        printf("    type   : %s (%" PRIu32 ")\n", ggml_type_name(ggml_type), ggml_type);
        printf("    dims   : [");
        for (uint32_t d = 0; d < n_dims; d++) {
            if (d > 0) {
                printf(" x ");
            }
            printf("%" PRIu64, dims[d]);
        }
        printf("]\n");
        printf("    offset : %" PRIu64 "\n", offset);

        free(name);
    }

    long end_pos = ftell(f);
    if (end_pos >= 0) {
        printf("\nParsed bytes before tensor data: %ld\n", end_pos);
    }

    fclose(f);
    return 0;
}
