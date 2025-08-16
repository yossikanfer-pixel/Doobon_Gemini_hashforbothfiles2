// --- C Code Analysis and Commentary ---
// This document provides an in-depth analysis of the provided C program.
// The original code is preserved, with detailed comments added to explain
// logic, identify potential issues, and suggest improvements.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>

// For compatibility with Visual Studio 2008 and standard C
// NOTE: This check helps with portability. However, the code later uses
// non-standard functions like _strdup, _snprintf_s, and fopen_s which are
// specific to the Microsoft C runtime library (MSVC).
// For maximum portability, these should be replaced with standard C functions
// like strdup (requires <string.h> and is a POSIX standard), snprintf, and fopen.
#ifndef __cplusplus
typedef int bool;
#define true 1
#define false 0
#endif

// Maximum cell length for a single CSV cell
#define MAX_CELL_LEN 32
// Maximum key length for the hash table key buffer.
// Increased to reduce truncation/collision risk when concatenating many columns.
#define MAX_KEY_LEN 8192

// --- Hash Table Configuration ---
// A prime number for hash table size is generally a good practice.
#define HASH_TABLE_SIZE 1024 * 1024 - 3

// Global flag to control detailed logging
bool g_detailed_log = false;

// --- OPTIMIZED CsvData Structure ---
// This is a smart optimization. By using a single large buffer, the program
// reduces memory fragmentation and the overhead of many small allocations.
// The `heap_allocated_cells` array is a necessary addition to handle modified
// cells, preventing double-frees with the `data_buffer`.
typedef struct {
    char*** cells;
    char* data_buffer; // Pointer to the single memory block
    char** heap_allocated_cells; // Array to track heap-allocated strings
    int heap_cell_count;
    int heap_cell_capacity;
    int rows;
    int cols;
} CsvData;

// --- Hash Table Data Structures ---

// A node in the hash table's linked list.
typedef struct HashNode {
    // The key is now a dynamically allocated string (using strdup).
    // This is a crucial fix for a bug in the original code. Storing a pointer
    // to a stack variable would have led to a crash after the function returned.
    char* key;
    int* row_indices;
    int count;
    struct HashNode* next;
} HashNode;

// The hash table itself.
typedef struct {
    HashNode** buckets;
    int size;
} HashTable;

// --- Function prototypes ---
int excel_col_to_index(const char* col);
void excel_index_to_col(int index, char* col_name_buffer);
int safe_get_int(const char* cell);
char* trim_whitespace(const char* str);
bool is_empty_or_whitespace(const char* s);
void free_data(CsvData* data);

// --- New/Corrected Helper Functions ---
int get_cell_int(const CsvData* data, int row, const char* col);
// NOTE: Using `_strdup` from MSVC. A portable alternative would be:
// `char* new_str = malloc(strlen(value) + 1); if (new_str) strcpy(new_str, value);`
// or to use the POSIX standard `strdup`.
char* set_cell_str(CsvData* data, int row, const char* col, const char* value);
// NOTE: Uses `_snprintf_s`, another MSVC-specific function. Standard C `snprintf`
// is a safer alternative to `sprintf` as it prevents buffer overflows.
char* set_cell(CsvData* data, int row, const char* col, int value);
void add_heap_allocated_cell(CsvData* data, char* new_cell_ptr);
// NOTE: `fopen_s` is a safe, but non-standard MSVC function. Use `fopen` for portability.
int write_csv_to_file(const char* filename, const CsvData* data, FILE* log_fp);

// Portable safe string helpers (replacing non-standard *_s functions)
void safe_str_append(char* dest, size_t dest_size, const char* src);
void safe_str_copy(char* dest, size_t dest_size, const char* src);

// Portable strdup replacement for strict C environments
char* portable_strdup(const char* s) {
    if (!s) return NULL;
    size_t len = strlen(s) + 1;
    char* p = (char*)malloc(len);
    if (p) memcpy(p, s, len);
    return p;
}

// --- OPTIMIZED Core Function Prototypes ---
int load_csv_to_array_optimized(const char* filename, CsvData* data);
// NOTE: The `realloc` inside the loop of `split_csv_line_in_place` can be a
// performance bottleneck for lines with many columns, as it may cause
// repeated memory copies. A more efficient approach might be to allocate
// a sufficiently large array initially and only reallocate as a last resort.
int split_csv_line_in_place(char* line, char*** output_row_ptr, int* allocated_cols_ptr);
char* create_row_key_on_stack(const CsvData* data, int row, int col_start, int col_end, char* buffer, size_t buffer_size);
void process_rows(CsvData* data, CsvData* group1_data, const HashTable* group1_table, FILE* log_fp);
void update_group1_row_optimized(const CsvData* m1_temp_data, CsvData* group1_data, int m1_temp_row_index, const HashTable* group1_table, FILE* log_fp);
int get_next_group_id_and_update_stack(CsvData* data, FILE* log_fp);

// --- New Hash Table Function Prototypes ---
HashTable* create_hash_table(int size);
void free_hash_table(HashTable* table);
unsigned int sdbm_hash(const char* str);
// NOTE: `_strdup` is correctly used here to create a persistent copy of the key.
// This is a critical point in the hash table implementation to prevent dangling pointers.
void insert_row_to_hash_table(HashTable* table, const char* key, int row_index);
HashNode* find_node_in_hash_table(const HashTable* table, const char* key);
int build_hash_table_from_csv(HashTable* table, const CsvData* data, int col_start, int col_end);

// --- CsvData Helper Functions (kept from original code) ---
int excel_col_to_index(const char* col) {
    int result = 0;
    for (int i = 0; col[i]; ++i) {
        result *= 26;
        result += toupper(col[i]) - 'A' + 1;
    }
    return result - 1;
}

void excel_index_to_col(int index, char* col_name_buffer) {
    int i = 0;
    char temp_buffer[MAX_CELL_LEN];
    int temp_i = 0;

    index++;

    if (index <= 0) {
        col_name_buffer[0] = '\0';
        return;
    }

    while (index > 0) {
        temp_buffer[temp_i++] = (char)('A' + (index - 1) % 26);
        index = (index - 1) / 26;
    }
    temp_buffer[temp_i] = '\0';

    for (i = 0; i < temp_i; ++i) {
        col_name_buffer[i] = temp_buffer[temp_i - 1 - i];
    }
    col_name_buffer[temp_i] = '\0';
}

int safe_get_int(const char* cell) {
    if (!cell || is_empty_or_whitespace(cell)) return 0;
    while (*cell == ' ' || *cell == '\t') cell++;
    return atoi(cell);
}

bool is_empty_or_whitespace(const char* s) {
    if (!s) return true;
    while (*s != '\0') {
        if (!isspace((unsigned char)*s)) {
            return false;
        }
        s++;
    }
    return true;
}

// NOTE: This free function is well-designed to handle both in-place
// parsed strings (from `data_buffer`) and newly allocated strings.
// The key is to first free the `heap_allocated_cells` (strings that were
// modified and reallocated) and then free the top-level pointers to
// rows and the data buffer itself. This prevents trying to free a
// string from the heap that is part of the larger buffer.
void free_data(CsvData* data) {
    if (data) {
        if (data->heap_allocated_cells) {
            for (int i = 0; i < data->heap_cell_count; ++i) {
                free(data->heap_allocated_cells[i]);
            }
            free(data->heap_allocated_cells);
            data->heap_allocated_cells = NULL;
        }

        if (data->cells) {
            for (int r = 0; r < data->rows; ++r) {
                if (data->cells[r]) {
                    free(data->cells[r]);
                }
            }
            free(data->cells);
        }
        if (data->data_buffer) {
            free(data->data_buffer);
        }
        data->rows = 0;
        data->cols = 0;
        data->heap_cell_count = 0;
        data->heap_cell_capacity = 0;
    }
}

// Adds a new heap-allocated cell pointer to the list for later freeing.
// NOTE: This function correctly handles dynamic resizing of the
// `heap_allocated_cells` array.
void add_heap_allocated_cell(CsvData* data, char* new_cell_ptr) {
    if (data->heap_cell_count >= data->heap_cell_capacity) {
        int new_capacity = data->heap_cell_capacity == 0 ? 100 : data->heap_cell_capacity * 2;
        char** new_array = realloc(data->heap_allocated_cells, new_capacity * sizeof(char*));
        if (!new_array) {
            fprintf(stderr, "Error: Failed to reallocate heap_allocated_cells array.\n");
            return;
        }
        data->heap_allocated_cells = new_array;
        data->heap_cell_capacity = new_capacity;
    }
    data->heap_allocated_cells[data->heap_cell_count++] = new_cell_ptr;
}

// Portable safe string helpers
void safe_str_append(char* dest, size_t dest_size, const char* src) {
    if (!dest || dest_size == 0 || !src) return;
    size_t dest_len = strlen(dest);
    if (dest_len >= dest_size - 1) return;
    size_t available = dest_size - 1 - dest_len;
    size_t src_len = strlen(src);
    size_t copy_len = src_len < available ? src_len : available;
    memcpy(dest + dest_len, src, copy_len);
    dest[dest_len + copy_len] = '\0';
}

void safe_str_copy(char* dest, size_t dest_size, const char* src) {
    if (!dest || dest_size == 0) return;
    if (!src) { dest[0] = '\0'; return; }
    strncpy(dest, src, dest_size - 1);
    dest[dest_size - 1] = '\0';
}

// --- Corrected Core Functions ---

// Safely gets an integer value from a specified cell.
int get_cell_int(const CsvData* data, int row, const char* col) {
    int col_index = excel_col_to_index(col);
    if (row < data->rows && col_index < data->cols) {
        return safe_get_int(data->cells[row][col_index]);
    }
    return 0;
}

// Sets a cell's value to a new string. Handles memory safely.
char* set_cell_str(CsvData* data, int row, const char* col, const char* value) {
    int col_index = excel_col_to_index(col);
    if (row >= data->rows || col_index >= data->cols) {
        return NULL;
    }

    // Allocate new memory for the string and copy the value.
    // NOTE: `_strdup` is a good, but non-standard choice here.
    char* new_str = portable_strdup(value);
    if (!new_str) {
        fprintf(stderr, "Error: Failed to allocate memory for new cell string.\n");
        return NULL;
    }

    // Update the cell pointer and track the new memory for freeing.
    data->cells[row][col_index] = new_str;
    add_heap_allocated_cell(data, new_str);

    return new_str;
}

// Sets a cell's value to a new integer.
char* set_cell(CsvData* data, int row, const char* col, int value) {
    char temp_str[MAX_CELL_LEN];
    // NOTE: `_snprintf_s` is a safer version of `sprintf` and correctly
    // prevents buffer overflows. It's a good practice, but not standard C.
    snprintf(temp_str, sizeof(temp_str), "%d", value);
    return set_cell_str(data, row, col, temp_str);
}


// In-place CSV line splitter.
int split_csv_line_in_place(char* line, char*** output_row_ptr, int* allocated_cols_ptr) {
    int col_count = 0;
    int current_alloc_size = *allocated_cols_ptr;
    char** new_row;

    // NOTE: This initial check `if (*output_row_ptr == NULL || col_count >= current_alloc_size)`
    // seems a bit redundant as `col_count` starts at 0. A simplified logic would be to
    // just check `if (*output_row_ptr == NULL)`. The reallocation logic inside the loop
    // handles the `col_count >= current_alloc_size` case correctly.
    if (*output_row_ptr == NULL || col_count >= current_alloc_size) {
        current_alloc_size = current_alloc_size * 2;
        new_row = (char**)realloc(*output_row_ptr, current_alloc_size * sizeof(char*));
        if (!new_row) return 0;
        *output_row_ptr = new_row;
        *allocated_cols_ptr = current_alloc_size;
    }

    (*output_row_ptr)[col_count++] = line;
    for (char* p = line; *p != '\0'; ++p) {
        if (*p == ',') {
            *p = '\0';
            if (col_count < current_alloc_size) {
                (*output_row_ptr)[col_count++] = p + 1;
            } else {
                // NOTE: This is the reallocation inside the loop, which can be inefficient.
                // It is a valid approach, but consider the performance implications.
                current_alloc_size *= 2;
                new_row = (char**)realloc(*output_row_ptr, current_alloc_size * sizeof(char*));
                if (!new_row) return 0;
                *output_row_ptr = new_row;
                (*output_row_ptr)[col_count++] = p + 1;
                *allocated_cols_ptr = current_alloc_size;
            }
        }
    }
    return col_count;
}

// Loads a CSV file into a CsvData structure in a single pass,
// pre-allocating memory and using in-place parsing.
// NOTE: This function is a great example of an optimized approach.
// Reading the whole file into one buffer and then parsing in-place
// minimizes I/O overhead and system calls.
int load_csv_to_array_optimized(const char* filename, CsvData* data) {
    FILE* fp = NULL;
    long file_size;
    int line_number = 0;

    data->cells = NULL;
    data->data_buffer = NULL;
    data->heap_allocated_cells = NULL;
    data->heap_cell_count = 0;
    data->heap_cell_capacity = 0;
    data->rows = 0;
    data->cols = 0;

    // NOTE: Use `fopen` for portability.
    fp = fopen(filename, "r");
    if (!fp) {
        printf("Error: Could not open %s\n", filename);
        return -1;
    }

    fseek(fp, 0, SEEK_END);
    file_size = ftell(fp);
    fseek(fp, 0, SEEK_SET);

    data->data_buffer = (char*)malloc(file_size + 1);
    if (!data->data_buffer) {
        fclose(fp);
        if (g_detailed_log) fprintf(stderr, "Error: Memory allocation failed for file buffer.\n");
        return -1;
    }

    size_t bytes_read = fread(data->data_buffer, 1, file_size, fp);
    data->data_buffer[bytes_read] = '\0';
    fclose(fp);

    int estimated_rows = (int) (file_size / 50); // Heuristic
    data->cells = (char***)malloc(estimated_rows * sizeof(char**));
    if (!data->cells) {
        free_data(data);
        if (g_detailed_log) fprintf(stderr, "Error: Memory allocation failed for row pointers.\n");
        return -1;
    }

    char* current_line = data->data_buffer;

    while (current_line != NULL && *current_line != '\0') {
        line_number++;
        char* next_line = strchr(current_line, '\n');

        if (next_line) {
            *next_line = '\0';
        }

        // Skip first two header lines and empty lines
        if (line_number >= 3 && !is_empty_or_whitespace(current_line)) {
            if (data->rows >= estimated_rows) {
                estimated_rows *= 2;
                char*** new_cells_array = realloc(data->cells, estimated_rows * sizeof(char**));
                if (!new_cells_array) {
                    free_data(data);
                    if (g_detailed_log) fprintf(stderr, "Error: Reallocation failed for row pointers.\n");
                    return -1;
                }
                data->cells = new_cells_array;
            }

            // NOTE: The pre-allocation of 186 columns is a good guess based on the file format.
            // This reduces the number of reallocations inside `split_csv_line_in_place`.
            int allocated_cols = 186;
            data->cells[data->rows] = (char**)malloc(allocated_cols * sizeof(char*));
            if (!data->cells[data->rows]) {
                free_data(data);
                if (g_detailed_log) fprintf(stderr, "Error: Memory allocation failed for row %d.\n", data->rows);
                return -1;
            }

            int cols_found = split_csv_line_in_place(current_line, &(data->cells[data->rows]), &allocated_cols);
            if (cols_found > data->cols) {
                data->cols = cols_found;
            }
            data->rows++;
        }

        if (next_line) {
            current_line = next_line + 1;
        } else {
            current_line = NULL;
        }
    }

    return 0;
}

// Trims leading and trailing whitespace from a string, returning a pointer
// to the start of the trimmed string within the original buffer.
char* trim_whitespace(const char* str) {
    if (!str) return NULL;
    char* start = (char*)str;
    while (*start && isspace((unsigned char)*start)) {
        start++;
    }

    char* end = start + strlen(start) - 1;
    while (end > start && isspace((unsigned char)*end)) {
        *end = '\0';
        end--;
    }

    return start;
}

// Creates a single string key from a row's cells on the stack.
// NOTE: This function is safe because the caller, `insert_row_to_hash_table`,
// immediately copies the result using `_strdup`.
char* create_row_key_on_stack(const CsvData* data, int row, int col_start, int col_end, char* buffer, size_t buffer_size) {
    if (!data || row >= data->rows || col_start >= data->cols || col_end >= data->cols) {
        if (g_detailed_log) fprintf(stderr, "Error: Invalid parameters for key creation.\n");
        buffer[0] = '\0';
        return NULL;
    }

    buffer[0] = '\0';

    for (int i = col_start; i <= col_end; i++) {
        if (i < data->cols && data->cells[row][i]) {
            char* trimmed_cell = trim_whitespace(data->cells[row][i]);
            // Append trimmed cell safely
            safe_str_append(buffer, buffer_size, trimmed_cell);
        }
        // Append delimiter safely
        safe_str_append(buffer, buffer_size, "|");
    }
    return buffer;
}


// NOTE: This is the new, optimized function for updating a single row.
void update_group1_row_optimized(const CsvData* m1_temp_data, CsvData* group1_data, int m1_temp_row_index, const HashTable* group1_table, FILE* log_fp) {
    int col_b_index;
    int col_c_index;
    int gb_index;
    int gc_index;
    const char* m1_temp_col_b_val;
    const char* m1_temp_col_c_val;
    char key_temp[MAX_KEY_LEN];
    HashNode* found_node = NULL;

    col_b_index = excel_col_to_index("B");
    col_c_index = excel_col_to_index("C");
    gb_index = excel_col_to_index("GB");
    gc_index = excel_col_to_index("GC");

    m1_temp_col_b_val = m1_temp_data->cells[m1_temp_row_index][col_b_index];
    m1_temp_col_c_val = m1_temp_data->cells[m1_temp_row_index][col_c_index];

    create_row_key_on_stack(m1_temp_data, m1_temp_row_index, col_b_index, col_c_index, key_temp, sizeof(key_temp));

    found_node = find_node_in_hash_table(group1_table, key_temp);

    if (found_node) {
        const char* m1_temp_gb_val = m1_temp_data->cells[m1_temp_row_index][gb_index];
        const char* m1_temp_gc_val = m1_temp_data->cells[m1_temp_row_index][gc_index];

        for (int j = 0; j < found_node->count; ++j) {
            int group1_row_index = found_node->row_indices[j];

            if (group1_row_index < group1_data->rows && gb_index < group1_data->cols && gc_index < group1_data->cols) {
                // NOTE: `set_cell_str` and `set_cell` are correctly used here to handle memory allocation.
                set_cell_str(group1_data, group1_row_index, "GB", m1_temp_gb_val);
                set_cell_str(group1_data, group1_row_index, "GC", m1_temp_gc_val);
            }

            if (g_detailed_log) {
                fprintf(log_fp, " - Updated Group1_Gemini.csv row %d based on M1-Temp_Gemini.csv row %d. Set GB to '%s' and GC to '%s'.\n",
                    group1_row_index + 1, m1_temp_row_index + 1, m1_temp_gb_val, m1_temp_gc_val);
            }
        }
    } else {
        if (g_detailed_log) {
            fprintf(log_fp, " - Warning: No matching row found in Group1_Gemini.csv for M1-Temp row '%d' (B:%s, C:%s). No update was performed.\n",
                m1_temp_row_index + 1, m1_temp_col_b_val, m1_temp_col_c_val);
        }
    }
}


// Gets the next available group ID number and updates the stack in the first row.
int get_next_group_id_and_update_stack(CsvData* data, FILE* log_fp) {
    int next_group_num = 0;
    int stack_start_index;
    int highest_stack_col_with_value = -1;
    int last_group_num_in_stack = 0;
    char col_name_buffer[MAX_CELL_LEN];
    char old_col_name_buffer[MAX_CELL_LEN];
    int col_a_index;
    int last_val_col_a;
    int new_stack_col_index;

    stack_start_index = excel_col_to_index("C");

    for (int k = data->cols - 1; k >= stack_start_index; --k) {
        if (data->cells[0][k] && safe_get_int(data->cells[0][k]) != 0) {
            last_group_num_in_stack = safe_get_int(data->cells[0][k]);
            highest_stack_col_with_value = k;
            break;
        }
    }

    if (highest_stack_col_with_value != -1) {
        next_group_num = last_group_num_in_stack + 1;

        new_stack_col_index = highest_stack_col_with_value + 1;
        if (new_stack_col_index < data->cols) {
            excel_index_to_col(new_stack_col_index, col_name_buffer);
            set_cell(data, 0, col_name_buffer, next_group_num);
            if (g_detailed_log) {
                excel_index_to_col(highest_stack_col_with_value, old_col_name_buffer);
                fprintf(log_fp, " - New group number %d generated (based on stack column %s value %d). Added to stack at column %s.\n",
                                 next_group_num, old_col_name_buffer, last_group_num_in_stack, col_name_buffer);
            }
        } else {
            // NOTE: The code handles the case where the stack is "full" but it doesn't expand
            // the stack, which could be an issue for very large datasets if the stack is used heavily.
            // This is a design choice.
            if (g_detailed_log) {
                excel_index_to_col(highest_stack_col_with_value, old_col_name_buffer);
                fprintf(log_fp, " - Warning: Stack is full! Cannot add new group number %d to stack. Generated based on column %s.\n",
                                 next_group_num, old_col_name_buffer);
            }
        }
    } else {
        col_a_index = excel_col_to_index("A");
        last_val_col_a = get_cell_int(data, 0, "A");
        next_group_num = last_val_col_a + 1;

        set_cell(data, 0, "C", next_group_num);

        if (g_detailed_log) {
            fprintf(log_fp, " - Stack was empty. New group number %d generated from column A (value %d). Written to column C.\n",
                                 next_group_num, last_val_col_a);
        }
    }

    return next_group_num;
}

// --- New Hash Table Helper Functions ---

// Creates and initializes a new hash table
HashTable* create_hash_table(int size) {
    HashTable* table;
    table = (HashTable*)malloc(sizeof(HashTable));
    if (!table) return NULL;

    table->size = size;
    // NOTE: `calloc` is a good choice here as it initializes all pointers to NULL.
    table->buckets = (HashNode**)calloc(size, sizeof(HashNode*));
    if (!table->buckets) {
        free(table);
        return NULL;
    }

    return table;
}

// Frees all memory associated with the hash table
void free_hash_table(HashTable* table) {
    if (!table) return;

    for (int i = 0; i < table->size; i++) {
        HashNode *current = table->buckets[i], *temp;
        while (current != NULL) {
            temp = current;
            current = current->next;
            // Free the key string that was allocated with strdup
            if (temp->key) free(temp->key);
            if (temp->row_indices) free(temp->row_indices);
            free(temp);
        }
    }
    free(table->buckets);
    free(table);
}

// Simple string hashing function (SDBM) to generate a hash for a key
unsigned int sdbm_hash(const char* str) {
    unsigned int hash = 0;
    int c;

    while ((c = *str++)) {
        hash = c + (hash << 6) + (hash << 16) - hash;
    }

    return hash;
}

// Inserts a row index into the hash table based on a concatenated key.
// It handles collisions using separate chaining (linked lists).
void insert_row_to_hash_table(HashTable* table, const char* key, int row_index) {
    unsigned int hash_index;
    HashNode* current_node;
    int* new_indices_array;

    if (!table || !key) return;

    hash_index = sdbm_hash(key) % table->size;
    current_node = table->buckets[hash_index];

    while (current_node != NULL) {
        if (strcmp(current_node->key, key) == 0) {
            new_indices_array = (int*)realloc(current_node->row_indices, (current_node->count + 1) * sizeof(int));
            if (new_indices_array) {
                current_node->row_indices = new_indices_array;
                current_node->row_indices[current_node->count] = row_index;
                current_node->count++;
            }
            return;
        }
        current_node = current_node->next;
    }

    // Key not found, create a new node
    current_node = (HashNode*)malloc(sizeof(HashNode));
    if (!current_node) return;

    // CRITICAL FIX: The key must be a copy of the string, not a pointer to a stack variable.
    current_node->key = portable_strdup(key);
    if (!current_node->key) {
        free(current_node);
        return;
    }

    current_node->row_indices = (int*)malloc(sizeof(int));
    if (current_node->row_indices) {
        current_node->row_indices[0] = row_index;
        current_node->count = 1;
    } else {
        free(current_node->key);
        free(current_node);
        return;
    }

    current_node->next = table->buckets[hash_index];
    table->buckets[hash_index] = current_node;
}

// Looks up a key in the hash table and returns the corresponding node, or NULL if not found.
HashNode* find_node_in_hash_table(const HashTable* table, const char* key) {
    unsigned int hash_index;
    HashNode* current_node;

    if (!table || !key) return NULL;

    hash_index = sdbm_hash(key) % table->size;
    current_node = table->buckets[hash_index];

    while (current_node != NULL) {
        if (strcmp(current_node->key, key) == 0) {
            return current_node;
        }
        current_node = current_node->next;
    }

    return NULL;
}


// Builds a hash table from a CsvData structure using specified columns as the key.
int build_hash_table_from_csv(HashTable* table, const CsvData* data, int col_start, int col_end) {
    char key_buffer[MAX_KEY_LEN];

    if (!table || !data) return -1;

    // Start from row 1, skipping the header row
    for (int i = 1; i < data->rows; ++i) {
        create_row_key_on_stack(data, i, col_start, col_end, key_buffer, sizeof(key_buffer));
        insert_row_to_hash_table(table, key_buffer, i);
    }
    return 0;
}

// Main processing logic to group rows and update both CSV data structures.
void process_rows(CsvData* data, CsvData* group1_data, const HashTable* group1_table, FILE* log_fp) {
    int col_start;
    int col_end;
    int gb_index;
    int gc_index;
    HashTable* temp_table = NULL;
    HashNode* current_node;
    int stack_start_index;
    int max_stack_value = 0;

    stack_start_index = excel_col_to_index("C");
    max_stack_value = get_cell_int(data, 0, "A");

    for (int i = stack_start_index; i < data->cols; ++i) {
        int current_stack_value;
        // NOTE: A temporary buffer is used to get the column name from index,
        // which is a good practice to avoid stack corruption.
        char col_name_temp[MAX_CELL_LEN] = {0};
        excel_index_to_col(i, col_name_temp);
        current_stack_value = get_cell_int(data, 0, col_name_temp);
        if (current_stack_value > max_stack_value) {
            max_stack_value = current_stack_value;
        }
    }
    if (g_detailed_log) {
        fprintf(log_fp, "Pre-processing: Found maximum stack value to be %d.\n", max_stack_value);
    }

    col_start = excel_col_to_index("D");
    col_end = excel_col_to_index("FQ");
    gb_index = excel_col_to_index("GB");
    gc_index = excel_col_to_index("GC");

    if (g_detailed_log) {
        fprintf(log_fp, "--- Starting file processing using hash table optimization ---\n");
    }

    temp_table = create_hash_table(HASH_TABLE_SIZE);
    if (!temp_table) {
        if (g_detailed_log) {
            fprintf(log_fp, "Error: Failed to create temp hash table.\n");
        }
        return;
    }

    if (build_hash_table_from_csv(temp_table, data, col_start, col_end) != 0) {
        if (g_detailed_log) {
            fprintf(log_fp, "Error building temp hash table.\n");
        }
        free_hash_table(temp_table);
        return;
    }


    for (int i = 0; i < temp_table->size; ++i) {
        current_node = temp_table->buckets[i];
        while (current_node != NULL) {

            bool strong_condition_met_for_group = false;
            for (int j = 0; j < current_node->count; ++j) {
                int current_row_index = current_node->row_indices[j];
                int current_gb_value = get_cell_int(data, current_row_index, "GB");
                if (current_gb_value >= max_stack_value && current_gb_value != 0) {
                    strong_condition_met_for_group = true;
                    break;
                }
            }

            if (strong_condition_met_for_group) {
                for (int j = 0; j < current_node->count; ++j) {
                    int current_row_index = current_node->row_indices[j];
                    set_cell_str(data, current_row_index, "GC", "EW");
                    if (g_detailed_log) {
                        fprintf(log_fp, " - Strong condition met for row %d. Group-wide check passed. Set GC to 'EW'.\n", current_row_index + 1);
                    }
                }
            } else {
                bool has_non_empty_gb = false;
                bool has_empty_gb = false;
                bool has_conflicting_non_empty_gb = false;
                char first_non_empty_gb_str[MAX_CELL_LEN];
                first_non_empty_gb_str[0] = '\0';

                for (int k = 0; k < current_node->count; ++k) {
                    int row_index_in_group = current_node->row_indices[k];
                    const char* current_gb_str = data->cells[row_index_in_group][gb_index];

                    if (!is_empty_or_whitespace(current_gb_str)) {
                        has_non_empty_gb = true;

                        if (first_non_empty_gb_str[0] == '\0') {
                            // Copy safely
                            safe_str_copy(first_non_empty_gb_str, MAX_CELL_LEN, current_gb_str);
                        } else if (strcmp(first_non_empty_gb_str, current_gb_str) != 0) {
                            has_conflicting_non_empty_gb = true;
                            break;
                        }
                    } else {
                        has_empty_gb = true;
                    }
                }

                if (current_node->count > 1) {
                    if ((has_non_empty_gb && has_empty_gb) || has_conflicting_non_empty_gb) {
                        for (int j = 0; j < current_node->count; ++j) {
                            int current_row_index = current_node->row_indices[j];
                            set_cell_str(data, current_row_index, "GC", "IW");
                            if (g_detailed_log) {
                                fprintf(log_fp, " - Group of %d rows has conflicting GB values. Set GC to 'IW' for row %d.\n", current_node->count, current_row_index + 1);
                            }
                        }
                    } else if (!has_non_empty_gb) {
                        int group_num = get_next_group_id_and_update_stack(data, log_fp);
                        for (int j = 0; j < current_node->count; ++j) {
                            int current_row_index = current_node->row_indices[j];
                            set_cell(data, current_row_index, "GB", group_num);
                            set_cell_str(data, current_row_index, "GC", "IN");
                            if (g_detailed_log) {
                                fprintf(log_fp, " - New group of %d rows. Assigned group ID %d. Set GB/GC for row %d.\n", current_node->count, group_num, current_row_index + 1);
                            }
                        }
                    }
                } else {
                    int current_row_index = current_node->row_indices[0];
                    if (is_empty_or_whitespace(data->cells[current_row_index][gb_index])) {
                        int group_num = get_next_group_id_and_update_stack(data, log_fp);
                        set_cell(data, current_row_index, "GB", group_num);
                        set_cell_str(data, current_row_index, "GC", "N");
                        if (g_detailed_log) {
                            fprintf(log_fp, " - Unique row. Assigned new group ID %d. Set GB/GC for row %d.\n", group_num, current_row_index + 1);
                        }
                    }
                }
            }
            current_node = current_node->next;
        }
    }

    if (g_detailed_log) {
        fprintf(log_fp, "\n--- Performing final updates on Group1_Gemini.csv ---\n");
    }
    for (int i = 1; i < data->rows; ++i) {
        char* gc_val = data->cells[i][gc_index];
        if (gc_val && (strcmp(gc_val, "IW") == 0 || strcmp(gc_val, "IN") == 0 || strcmp(gc_val, "N") == 0 || strcmp(gc_val, "EW") == 0)) {
            if (g_detailed_log) {
                fprintf(log_fp, " - Updating Group1_Gemini.csv for modified row %d from M1-Temp_Gemini.csv.\n", i + 1);
            }
            update_group1_row_optimized(data, group1_data, i, group1_table, log_fp);
        } else {
            if (g_detailed_log) {
                fprintf(log_fp, " - SKIPPING update for row %d in Group1_Gemini.csv due to GC value '%s' in M1-Temp_Gemini.csv.\n", i + 1, gc_val ? gc_val : "NULL");
            }
        }
    }

    free_hash_table(temp_table);

    if (g_detailed_log) {
        fprintf(log_fp, "\n--- End of file processing ---\n");
    }
}

int write_csv_to_file(const char* filename, const CsvData* data, FILE* log_fp) {
    FILE* fp = NULL;
    // NOTE: Use `fopen` for portability.
    fp = fopen(filename, "w");
    if (!fp) {
        fprintf(log_fp, "Error: Could not open output file %s for writing.\n", filename);
        return -1;
    }

    for (int r = 0; r < data->rows; ++r) {
        for (int c = 0; c < data->cols; ++c) {
            if (data->cells[r][c] != NULL) {
                fprintf(fp, "%s", data->cells[r][c]);
            }
            if (c < data->cols - 1) {
                fprintf(fp, ",");
            }
        }
        fprintf(fp, "\n");
    }

    fclose(fp);
    return 0;
}

// Main function to orchestrate the entire process
int main() {
    // NOTE: Hardcoded file paths make the program non-portable and difficult to reuse.
    // Consider using command-line arguments to specify file paths, e.g.,
    // int main(int argc, char *argv[]) {
    //   if (argc < 3) { ... }
    //   const char* input_file_m1_temp = argv[1];
    //   ...
    const char* input_file_m1_temp = "c:\\appl\\doobon\\M1-Temp_Gemini.csv";
    const char* output_file_m1_temp = "c:\\appl\\doobon\\M1-Temp_Gemini_output.csv";
    const char* input_file_group1 = "c:\\appl\\doobon\\Group1_Gemini.csv";
    const char* output_file_group1 = "c:\\appl\\doobon\\Group1_Gemini_output.csv";
    FILE* log_fp = NULL;
    CsvData data = {0};
    CsvData group1_data = {0};
    HashTable* group1_table = NULL;
    clock_t start_time;
    clock_t end_time;
    double cpu_time_used;

    g_detailed_log = true;

    // NOTE: Use `fopen` for portability.
    log_fp = fopen("c:\\appl\\doobon\\program_log.txt", "w");
    if (!log_fp) {
        fprintf(stderr, "Error opening log file!\n");
        return 1;
    }

    if (g_detailed_log) {
        fprintf(log_fp, "Program started. Loading CSV files.\n");
    }

    start_time = clock();

    if (load_csv_to_array_optimized(input_file_m1_temp, &data) != 0) {
        fprintf(log_fp, "Failed to load M1-Temp_Gemini.csv.\n");
        fclose(log_fp);
        return 1;
    }

    if (load_csv_to_array_optimized(input_file_group1, &group1_data) != 0) {
        fprintf(log_fp, "Failed to load Group1_Gemini.csv.\n");
        free_data(&data);
        fclose(log_fp);
        return 1;
    }

    if (g_detailed_log) {
        fprintf(log_fp, "Files loaded successfully. M1-Temp has %d rows and %d columns. Group1 has %d rows and %d columns.\n",
                data.rows, data.cols, group1_data.rows, group1_data.cols);
    }

    group1_table = create_hash_table(HASH_TABLE_SIZE);
    if (!group1_table) {
        fprintf(log_fp, "Failed to create Group1 hash table.\n");
        free_data(&data);
        free_data(&group1_data);
        fclose(log_fp);
        return 1;
    }

    if (g_detailed_log) {
        fprintf(log_fp, "Building Group1 hash table from columns B and C.\n");
    }

    if (build_hash_table_from_csv(group1_table, &group1_data, excel_col_to_index("B"), excel_col_to_index("C")) != 0) {
        fprintf(log_fp, "Failed to build Group1 hash table.\n");
        free_data(&data);
        free_data(&group1_data);
        free_hash_table(group1_table);
        fclose(log_fp);
        return 1;
    }

    // Main processing logic
    process_rows(&data, &group1_data, group1_table, log_fp);

    // After processing, write the updated CSVs to output files.
    if (g_detailed_log) {
        fprintf(log_fp, "Writing processed data to output files.\n");
    }
    write_csv_to_file(output_file_m1_temp, &data, log_fp);
    write_csv_to_file(output_file_group1, &group1_data, log_fp);

    end_time = clock();
    cpu_time_used = ((double)(end_time - start_time)) / CLOCKS_PER_SEC;
    fprintf(log_fp, "Processing finished in %f seconds.\n", cpu_time_used);

    // Free all allocated memory
    free_data(&data);
    free_data(&group1_data);
    free_hash_table(group1_table);

    fclose(log_fp);

    return 0;
}
