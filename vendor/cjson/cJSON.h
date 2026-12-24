#ifndef CJSON_H
#define CJSON_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct cJSON {
    struct cJSON *next;
    struct cJSON *prev;
    struct cJSON *child;
    int type;
    char *valuestring;
    int valueint;
    double valuedouble;
    char *string;
} cJSON;

#define cJSON_Invalid 0
#define cJSON_False   1
#define cJSON_True    2
#define cJSON_NULL    3
#define cJSON_Number  4
#define cJSON_String  5
#define cJSON_Array   6
#define cJSON_Object  7

/* Creation */
cJSON *cJSON_CreateObject(void);
cJSON *cJSON_CreateArray(void);
cJSON *cJSON_CreateString(const char *string);
cJSON *cJSON_CreateNumber(double num);
cJSON *cJSON_CreateBool(int b);
cJSON *cJSON_CreateNull(void);

/* Add to container */
void cJSON_AddItemToArray(cJSON *array, cJSON *item);
void cJSON_AddItemToObject(cJSON *object, const char *string, cJSON *item);

/* Remove / delete */
cJSON *cJSON_DetachItemFromObject(cJSON *object, const char *string);
void cJSON_Delete(cJSON *c);

/* Get */
cJSON *cJSON_GetObjectItem(const cJSON *object, const char *string);
const char *cJSON_GetStringValue(const cJSON *item);
double cJSON_GetNumberValue(const cJSON *item);
int cJSON_GetBoolValue(const cJSON *item);

/* Serialize / parse */
char *cJSON_Print(const cJSON *item);
cJSON *cJSON_Parse(const char *value);

#ifdef __cplusplus
}
#endif

#endif /* CJSON_H */
