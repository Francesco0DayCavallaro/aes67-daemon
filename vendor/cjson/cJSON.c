#include "cJSON.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static const char *ep;

static const char *cJSON_ParseValue(cJSON *item, const char *value);
static void cJSON_PrintValue(const cJSON *item, char **out, int *len, int *cap, int depth, int fmt);
static char *cJSON_PrintString(const char *string);

static char *cJSON_strdup(const char *s) {
    size_t len = strlen(s) + 1;
    char *copy = (char *)malloc(len);
    if (copy) memcpy(copy, s, len);
    return copy;
}

static void cJSON_SkipWhitespace(const char **s) {
    while (**s && (**s == ' ' || **s == '\t' || **s == '\n' || **s == '\r')) (*s)++;
}

static cJSON *cJSON_NewItem(void) {
    cJSON *item = (cJSON *)calloc(1, sizeof(cJSON));
    return item;
}

static const char *cJSON_ParseString(cJSON *item, const char *value) {
    if (!value || *value != '"') { ep = value; return 0; }
    value++;
    size_t cap = 64, len = 0;
    char *out = (char *)malloc(cap);
    if (!out) { ep = value; return 0; }
    while (*value && *value != '"') {
        if (len + 1 >= cap) {
            cap *= 2;
            char *tmp = (char *)realloc(out, cap);
            if (!tmp) { free(out); ep = value; return 0; }
            out = tmp;
        }
        if (*value == '\\') {
            value++;
            switch (*value) {
                case 'b': out[len++] = '\b'; break;
                case 'f': out[len++] = '\f'; break;
                case 'n': out[len++] = '\n'; break;
                case 'r': out[len++] = '\r'; break;
                case 't': out[len++] = '\t'; break;
                case '"': out[len++] = '"'; break;
                case '\\': out[len++] = '\\'; break;
                case '/': out[len++] = '/'; break;
                default: out[len++] = *value; break;
            }
        } else {
            out[len++] = *value;
        }
        value++;
    }
    if (*value != '"') { free(out); ep = value; return 0; }
    out[len] = '\0';
    item->valuestring = out;
    item->type = cJSON_String;
    return value + 1;
}

static const char *cJSON_ParseNumber(cJSON *item, const char *value) {
    const char *start = value;
    if (*value == '-') value++;
    while (*value >= '0' && *value <= '9') value++;
    if (*value == '.') {
        value++;
        while (*value >= '0' && *value <= '9') value++;
    }
    if (*value == 'e' || *value == 'E') {
        value++;
        if (*value == '+' || *value == '-') value++;
        while (*value >= '0' && *value <= '9') value++;
    }
    char *end = 0;
    double d = strtod(start, &end);
    item->valuedouble = d;
    item->valueint = (int)d;
    item->type = cJSON_Number;
    return end ? end : value;
}

static const char *cJSON_ParseArray(cJSON *item, const char *value) {
    if (!value || *value != '[') { ep = value; return 0; }
    value++;
    cJSON_SkipWhitespace(&value);
    if (*value == ']') { item->type = cJSON_Array; return value + 1; }
    cJSON *first = 0, *last = 0;
    while (*value) {
        cJSON_SkipWhitespace(&value);
        if (*value == ',') { value++; continue; }
        if (*value == ']') { item->type = cJSON_Array; item->child = first; return value + 1; }
        cJSON *new_item = cJSON_NewItem();
        if (!new_item) return 0;
        value = cJSON_ParseValue(new_item, value);
        if (!value) { cJSON_Delete(first); return 0; }
        if (!first) { first = new_item; last = new_item; }
        else { last->next = new_item; new_item->prev = last; last = new_item; }
        cJSON_SkipWhitespace(&value);
    }
    ep = value;
    cJSON_Delete(first);
    return 0;
}

static const char *cJSON_ParseObject(cJSON *item, const char *value) {
    if (!value || *value != '{') { ep = value; return 0; }
    value++;
    cJSON_SkipWhitespace(&value);
    if (*value == '}') { item->type = cJSON_Object; return value + 1; }
    cJSON *first = 0, *last = 0;
    while (*value) {
        cJSON_SkipWhitespace(&value);
        if (*value == ',') { value++; continue; }
        if (*value == '}') { item->type = cJSON_Object; item->child = first; return value + 1; }
        cJSON *name_item = cJSON_NewItem();
        if (!name_item) return 0;
        value = cJSON_ParseString(name_item, value);
        if (!value) { cJSON_Delete(name_item); cJSON_Delete(first); return 0; }
        cJSON_SkipWhitespace(&value);
        if (*value != ':') { cJSON_Delete(name_item); cJSON_Delete(first); ep = value; return 0; }
        value++;
        cJSON_SkipWhitespace(&value);
        cJSON *new_item = cJSON_NewItem();
        if (!new_item) { cJSON_Delete(name_item); cJSON_Delete(first); return 0; }
        /* Il nome della chiave appartiene all'elemento figlio (new_item),
         * non al contenitore (item). */
        new_item->string = name_item->valuestring;
        name_item->valuestring = 0;
        cJSON_Delete(name_item);
        value = cJSON_ParseValue(new_item, value);
        if (!value) { cJSON_Delete(first); return 0; }
        if (!first) { first = new_item; last = new_item; }
        else { last->next = new_item; new_item->prev = last; last = new_item; }
        cJSON_SkipWhitespace(&value);
    }
    ep = value;
    cJSON_Delete(first);
    return 0;
}

static const char *cJSON_ParseValue(cJSON *item, const char *value) {
    if (!value) return 0;
    cJSON_SkipWhitespace(&value);
    switch (*value) {
        case '{': return cJSON_ParseObject(item, value);
        case '[': return cJSON_ParseArray(item, value);
        case '"': return cJSON_ParseString(item, value);
        case 't': if (strncmp(value, "true", 4) == 0) { item->type = cJSON_True; return value + 4; } break;
        case 'f': if (strncmp(value, "false", 5) == 0) { item->type = cJSON_False; return value + 5; } break;
        case 'n': if (strncmp(value, "null", 4) == 0) { item->type = cJSON_NULL; return value + 4; } break;
        case '-': case '0': case '1': case '2': case '3': case '4':
        case '5': case '6': case '7': case '8': case '9': return cJSON_ParseNumber(item, value);
        default: break;
    }
    ep = value;
    return 0;
}

cJSON *cJSON_Parse(const char *value) {
    ep = 0;
    cJSON *item = cJSON_NewItem();
    if (!item) return 0;
    const char *end = cJSON_ParseValue(item, value);
    if (!end) { cJSON_Delete(item); return 0; }
    cJSON_SkipWhitespace(&end);
    if (*end) { cJSON_Delete(item); ep = end; return 0; }
    return item;
}

static void cJSON_PrintArray(const cJSON *item, char **out, int *len, int *cap, int depth, int fmt);
static void cJSON_PrintObject(const cJSON *item, char **out, int *len, int *cap, int depth, int fmt);

static void print_append(char **out, int *len, int *cap, const char *s, size_t slen) {
    if (*len + slen + 1 >= *cap) {
        *cap = (*len + slen + 1) * 2;
        char *tmp = (char *)realloc(*out, *cap);
        if (!tmp) { free(*out); *out = 0; return; }
        *out = tmp;
    }
    memcpy(*out + *len, s, slen);
    *len += slen;
    (*out)[*len] = '\0';
}

static void print_indent(char **out, int *len, int *cap, int depth, int fmt) {
    if (!fmt) return;
    print_append(out, len, cap, "\n", 1);
    for (int i = 0; i < depth; i++) print_append(out, len, cap, "  ", 2);
}

static char *cJSON_PrintString(const char *string) {
    size_t len = strlen(string);
    size_t cap = len * 2 + 4;
    char *out = (char *)malloc(cap);
    if (!out) return 0;
    int pos = 0;
    out[pos++] = '"';
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)string[i];
        if (c == '"') { out[pos++]='\\'; out[pos++]='"'; }
        else if (c == '\\') { out[pos++]='\\'; out[pos++]='\\'; }
        else if (c == '\b') { out[pos++]='\\'; out[pos++]='b'; }
        else if (c == '\f') { out[pos++]='\\'; out[pos++]='f'; }
        else if (c == '\n') { out[pos++]='\\'; out[pos++]='n'; }
        else if (c == '\r') { out[pos++]='\\'; out[pos++]='r'; }
        else if (c == '\t') { out[pos++]='\\'; out[pos++]='t'; }
        else if (c < 32) {
            pos += sprintf(out + pos, "\\u%04x", c);
        } else {
            out[pos++] = c;
        }
    }
    out[pos++] = '"';
    out[pos] = '\0';
    return out;
}

static void cJSON_PrintValue(const cJSON *item, char **out, int *len, int *cap, int depth, int fmt) {
    switch (item->type) {
        case cJSON_False: print_append(out, len, cap, "false", 5); break;
        case cJSON_True: print_append(out, len, cap, "true", 4); break;
        case cJSON_NULL: print_append(out, len, cap, "null", 4); break;
        case cJSON_Number:
            {
                char buf[64];
                int n = sprintf(buf, "%.17g", item->valuedouble);
                print_append(out, len, cap, buf, (size_t)n);
            }
            break;
        case cJSON_String:
            {
                char *s = cJSON_PrintString(item->valuestring ? item->valuestring : "");
                if (s) { print_append(out, len, cap, s, strlen(s)); free(s); }
            }
            break;
        case cJSON_Array: cJSON_PrintArray(item, out, len, cap, depth, fmt); break;
        case cJSON_Object: cJSON_PrintObject(item, out, len, cap, depth, fmt); break;
        default: break;
    }
}

static void cJSON_PrintArray(const cJSON *item, char **out, int *len, int *cap, int depth, int fmt) {
    print_append(out, len, cap, "[", 1);
    cJSON *child = item->child;
    if (child) {
        print_indent(out, len, cap, depth + 1, fmt);
        cJSON_PrintValue(child, out, len, cap, depth + 1, fmt);
        child = child->next;
        while (child) {
            print_append(out, len, cap, ",", 1);
            print_indent(out, len, cap, depth + 1, fmt);
            cJSON_PrintValue(child, out, len, cap, depth + 1, fmt);
            child = child->next;
        }
        print_indent(out, len, cap, depth, fmt);
    }
    print_append(out, len, cap, "]", 1);
}

static void cJSON_PrintObject(const cJSON *item, char **out, int *len, int *cap, int depth, int fmt) {
    print_append(out, len, cap, "{", 1);
    cJSON *child = item->child;
    if (child) {
        print_indent(out, len, cap, depth + 1, fmt);
        char *key = cJSON_PrintString(child->string ? child->string : "");
        print_append(out, len, cap, key, strlen(key));
        free(key);
        print_append(out, len, cap, fmt ? ": " : ":", fmt ? 2 : 1);
        cJSON_PrintValue(child, out, len, cap, depth + 1, fmt);
        child = child->next;
        while (child) {
            print_append(out, len, cap, ",", 1);
            print_indent(out, len, cap, depth + 1, fmt);
            key = cJSON_PrintString(child->string ? child->string : "");
            print_append(out, len, cap, key, strlen(key));
            free(key);
            print_append(out, len, cap, fmt ? ": " : ":", fmt ? 2 : 1);
            cJSON_PrintValue(child, out, len, cap, depth + 1, fmt);
            child = child->next;
        }
        print_indent(out, len, cap, depth, fmt);
    }
    print_append(out, len, cap, "}", 1);
}

char *cJSON_Print(const cJSON *item) {
    char *out = (char *)malloc(256);
    if (!out) return 0;
    out[0] = '\0';
    int len = 0, cap = 256;
    cJSON_PrintValue(item, &out, &len, &cap, 0, 1);
    return out;
}

cJSON *cJSON_CreateObject(void) {
    cJSON *item = cJSON_NewItem();
    if (item) item->type = cJSON_Object;
    return item;
}

cJSON *cJSON_CreateArray(void) {
    cJSON *item = cJSON_NewItem();
    if (item) item->type = cJSON_Array;
    return item;
}

cJSON *cJSON_CreateString(const char *string) {
    cJSON *item = cJSON_NewItem();
    if (item) {
        item->type = cJSON_String;
        item->valuestring = cJSON_strdup(string ? string : "");
    }
    return item;
}

cJSON *cJSON_CreateNumber(double num) {
    cJSON *item = cJSON_NewItem();
    if (item) {
        item->type = cJSON_Number;
        item->valuedouble = num;
        item->valueint = (int)num;
    }
    return item;
}

cJSON *cJSON_CreateBool(int b) {
    cJSON *item = cJSON_NewItem();
    if (item) {
        item->type = b ? cJSON_True : cJSON_False;
    }
    return item;
}

cJSON *cJSON_CreateNull(void) {
    cJSON *item = cJSON_NewItem();
    if (item) item->type = cJSON_NULL;
    return item;
}

void cJSON_AddItemToArray(cJSON *array, cJSON *item) {
    if (!array || !item) return;
    cJSON *child = array->child;
    if (!child) { array->child = item; }
    else {
        while (child->next) child = child->next;
        child->next = item;
        item->prev = child;
    }
}

void cJSON_AddItemToObject(cJSON *object, const char *string, cJSON *item) {
    if (!object || !item || !string) return;
    cJSON_DetachItemFromObject(object, string);
    item->string = cJSON_strdup(string);
    cJSON_AddItemToArray(object, item);
}

cJSON *cJSON_DetachItemFromObject(cJSON *object, const char *string) {
    if (!object || !string) return 0;
    cJSON *child = object->child;
    while (child) {
        if (child->string && strcmp(child->string, string) == 0) {
            if (child->prev) child->prev->next = child->next;
            else object->child = child->next;
            if (child->next) child->next->prev = child->prev;
            child->next = 0; child->prev = 0;
            return child;
        }
        child = child->next;
    }
    return 0;
}

void cJSON_Delete(cJSON *c) {
    cJSON *next;
    while (c) {
        next = c->next;
        if (c->child) cJSON_Delete(c->child);
        free(c->valuestring);
        free(c->string);
        free(c);
        c = next;
    }
}

cJSON *cJSON_GetObjectItem(const cJSON *object, const char *string) {
    cJSON *child = object ? object->child : 0;
    while (child) {
        if (child->string && strcmp(child->string, string) == 0) return child;
        child = child->next;
    }
    return 0;
}

const char *cJSON_GetStringValue(const cJSON *item) {
    return (item && item->type == cJSON_String) ? item->valuestring : 0;
}

double cJSON_GetNumberValue(const cJSON *item) {
    return (item && item->type == cJSON_Number) ? item->valuedouble : 0.0;
}

int cJSON_GetBoolValue(const cJSON *item) {
    return (item && (item->type == cJSON_True)) ? 1 : 0;
}
