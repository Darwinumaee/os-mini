#include <string.h>
#include <stdint.h>

typedef unsigned int uint32_t;
typedef unsigned short uint16_t;
typedef unsigned char uint8_t;

/* Prototipos - entry.S llama a kernel_main */
void kernel_main();

/* ---- VGA text output ---- */
static volatile uint16_t* video = (uint16_t*)0xB8000;
static int term_x = 0;
static int term_y = 0;

/* putchar: escribe un carácter en pantalla (VGA text mode)
 * Cada celda de texto en VGA tiene 2 bytes: [char, atributo]
 * Aquí ponemos atributo 0x07 (gris sobre negro).
 */
void putchar(char c){
    if(c == '\n'){
        term_x = 0;
        term_y++;
        if(term_y >= 25) term_y = 24; // no scroll simple
        return;
    }
    uint16_t attr = 0x07 << 8;
    uint16_t val = (uint8_t)c | attr;
    video[term_y*80 + term_x] = val;
    term_x++;
    if(term_x >= 80){
        term_x = 0;
        term_y++;
        if(term_y >= 25) term_y = 24;
    }
}

/* kputs: escribe una cadena */
void kputs(const char* s){
    while(*s) putchar(*s++);
}

/* clear_screen: limpia la pantalla */
void clear_screen(){
    for(int y=0;y<25;y++){
        for(int x=0;x<80;x++){
            video[y*80 + x] = (uint16_t)(' ' | (0x07<<8));
        }
    }
    term_x = term_y = 0;
}

/* ---- I/O de puertos (lectura/escritura directa) ----
 * inb/outb usan instrucciones de E/S (assembly).
 */

static inline void outb(uint16_t port, uint8_t val){
    /* escribe val al puerto I/O (outb) */
    __asm__ __volatile__ ("outb %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint8_t inb(uint16_t port){
    uint8_t ret;
    __asm__ __volatile__ ("inb %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

/* ---- Teclado PS/2 (lectura de scancode) ----
 * Puerto 0x64: status, puerto 0x60: datos (scancode).
 * Método: bloqueante, espera bit 0 de status = 1 (output buffer full).
 */
char scancode_to_ascii(uint8_t sc){
    /*
     * Mapa de scancodes PS/2 Set 1
     * Teclado Español (ISO)
     * Solo minúsculas, sin Shift ni AltGr
     */

    static const char map[128] = {
        0,27,'1','2','3','4','5','6','7','8','9','0','\'','¡','\b','\t','q','w','e','r','t','y','u','i','o','p','`','+', '\n',0,'a','s','d','f','g','h','j','k','l','ñ','´','º',0,'<','z','x','c','v','b','n','m',',','.','-',  0,'*', 0,' ', 0
    };
    if(sc < 128)
        return map[sc];
    return 0;
}

/* read_key: bloqueante, retorna un carácter ASCII */
char read_key(){
    uint8_t sc;
    while(1){
        /* leer status */
        uint8_t status = inb(0x64);
        if(status & 1){ /* output buffer full */
            sc = inb(0x60);
            /* cuando la tecla se suelta, sc tiene el bit 7 set; ignoramos esos */
            if(sc & 0x80) continue;
            char c = scancode_to_ascii(sc);
            if(c) return c;
        }
        /* pausa ligera para no quemar CPU */
       // __asm__ __volatile__("hlt");
    }
}

/* read_line: lee una línea desde teclado (enter termina). Soporta backspace */
void read_line(char* buf, int max){
    int i = 0;
    for(;;){
        char c = read_key();
        if(c == '\n' || c == '\r'){
            putchar('\n');
            buf[i] = 0;
            return;
        } else if(c == 8 || c == 0x7f){ /* backspace */
            if(i>0){
                i--;
                /* retrocede el cursor y pone espacio */
                if(term_x==0){
                    if(term_y>0){ term_y--; term_x = 79;
                    }
                } else {
                    term_x--;
                    video[term_y*80 + term_x] = (uint16_t)(' ' | (0x07<<8));
                }
            }
        } else {
            if(i < max-1){
                buf[i++] = c;
                putchar(c);
            }
        }
    }
}

/* ---- Filesystem en RAM (muy simple) ----
 * Estructura:
 * - Max 16 directorios en root, cada directorio hasta 32 archivos.
 * - Archivos guardados como bloques contiguos en memoria (char array).
 */

#define MAX_DIRS 16
#define MAX_FILES_PER_DIR 32
#define MAX_NAME 16
#define FILE_DATA_SIZE 4096 /* por archivo */

typedef struct {
    char name[MAX_NAME];
    int size;
    char data[FILE_DATA_SIZE];
} ram_file_t;

typedef struct {
    char name[MAX_NAME];
    int file_count;
    ram_file_t files[MAX_FILES_PER_DIR];
} ram_dir_t;

/* El FS */
static ram_dir_t root_dirs[MAX_DIRS];
static int root_dir_count = 0;
static int cwd_index = -1; /* índice del directorio actual, -1 = root list */

void fs_init(){
    /* crear directorio "/" por default */
    for(int i=0;i<MAX_DIRS;i++){
        root_dirs[i].name[0] = 0;
        root_dirs[i].file_count = 0;
    }
    /* creamos un directorio por defecto "root" para simplicidad */
    root_dir_count = 1;
    for(int i=0;i<MAX_NAME;i++) root_dirs[0].name[i]=0;
    const char *d = "root";
    for(int i=0; d[i] && i<MAX_NAME-1; i++) root_dirs[0].name[i]=d[i];
    root_dirs[0].file_count = 0;
    cwd_index = 0;
}

/* encontrar directorio por nombre, devuelve índice o -1 */
int fs_find_dir(const char* name){
    for(int i=0;i<root_dir_count;i++){
        int ok = 1;
        for(int j=0;j<MAX_NAME;j++){
            char a = root_dirs[i].name[j];
            char b = (j < (int)strlen(name)) ? name[j] : 0;
            if(a != b){ ok = 0; break; }
            if(a==0 && b==0) break;
        }
        if(ok) return i;
    }
    return -1;
}

/* crear directorio */
int fs_mkdir(const char* name){
    if(root_dir_count >= MAX_DIRS) return -1;
    /* verificar duplicado */
    if(fs_find_dir(name) != -1) return -2;
    int idx = root_dir_count++;
    for(int i=0;i<MAX_NAME;i++) root_dirs[idx].name[i]=0;
    for(int i=0; name[i] && i<MAX_NAME-1; i++) root_dirs[idx].name[i]=name[i];
    root_dirs[idx].file_count = 0;
    return idx;
}

/* crear archivo (vacío) en directorio dir_idx. Devuelve 0 éxito, -1 error */
int fs_create_file(int dir_idx, const char* name){
    if(dir_idx <0 || dir_idx >= root_dir_count) return -1;
    ram_dir_t* d = &root_dirs[dir_idx];
    if(d->file_count >= MAX_FILES_PER_DIR) return -1;
    /* verificar duplicado */
    for(int i=0;i<d->file_count;i++){
        if(strcmp(d->files[i].name, name)==0) return -2;
    }
    int fidx = d->file_count++;
    for(int i=0;i<MAX_NAME;i++) d->files[fidx].name[i]=0;
    for(int i=0; name[i] && i<MAX_NAME-1; i++) d->files[fidx].name[i]=name[i];
    d->files[fidx].size = 0;
    return 0;
}

/* buscar archivo por nombre, devuelve puntero o NULL */
ram_file_t* fs_find_file(int dir_idx, const char* name){
    if(dir_idx <0 || dir_idx >= root_dir_count) return 0;
    ram_dir_t* d = &root_dirs[dir_idx];
    for(int i=0;i<d->file_count;i++){
        if(strcmp(d->files[i].name, name)==0) return &d->files[i];
    }
    return 0;
}

/* copiar archivo dentro del mismo FS: copia contenido */
int fs_copy_file(int dir_idx, const char* src, const char* dst){
    ram_file_t* s = fs_find_file(dir_idx, src);
    if(!s) return -1;
    /* crear dst */
    if(fs_create_file(dir_idx, dst) != 0) return -2;
    ram_file_t* t = fs_find_file(dir_idx, dst);
    if(!t) return -3;
    /* copiar bytes */
    int n = s->size;
    if(n > FILE_DATA_SIZE) n = FILE_DATA_SIZE;
    for(int i=0;i<n;i++) t->data[i] = s->data[i];
    t->size = n;
    return 0;
}

/* Escribir contenido (texto) en un archivo (sobrescribe) */
int fs_write_file_from_buffer(int dir_idx, const char* name, const char* buf, int len){
    ram_file_t* f = fs_find_file(dir_idx, name);
    if(!f){
        if(fs_create_file(dir_idx, name) != 0) return -1;
        f = fs_find_file(dir_idx, name);
        if(!f) return -1;
    }
    int n = len;
    if(n > FILE_DATA_SIZE) n = FILE_DATA_SIZE;
    for(int i=0;i<n;i++) f->data[i] = buf[i];
    f->size = n;
    return 0;
}

/* ---- Utilidades para parsing de comandos ---- */
int startswith(const char* s, const char* pre){
    while(*pre){
        if(*pre != *s) return 0;
        pre++; s++;
    }
    return 1;
}

/* tokeniza por espacios - simple */
int tokenize(char* line, char* argv[], int max){
    int argc = 0;
    char* p = line;
    while(*p && argc < max){
        while(*p == ' ') p++;
        if(!*p) break;
        argv[argc++] = p;
        while(*p && *p != ' ') p++;
        if(*p == ' '){ *p = 0; p++; }
    }
    return argc;
}

/* ---- Implementación de comandos ---- */

void cmd_pwd(){
    kputs("/");
    kputs(root_dirs[cwd_index].name);
    kputs("\n");
}

void cmd_ls(){
    ram_dir_t* d = &root_dirs[cwd_index];
    kputs("Files:\n");
    for(int i=0;i<d->file_count;i++){
        kputs("  ");
        kputs(d->files[i].name);
        kputs("\n");
    }
}

/* mkdir <name> */
void cmd_mkdir(char* name){
    if(!name){ kputs("mkdir: faltan argumentos\n"); return; }
    int r = fs_mkdir(name);
    if(r >= 0) { kputs("Directorio creado\n"); return; }
    if(r == -2) { kputs("mkdir: directorio ya existe\n"); return; }
    kputs("mkdir: error\n");
}

/* cd <name|..> */
void cmd_cd(char* name){
    if(!name){ kputs("cd: faltan argumentos\n"); return; }
    if(strcmp(name, "..")==0){
        /* en este FS simple, solo volvemos a root (índice 0) */
        cwd_index = 0;
        kputs("cd ..\n");
        return;
    }
    int idx = fs_find_dir(name);
    if(idx >= 0){
        cwd_index = idx;
        kputs("cd: ok\n");
    } else {
        kputs("cd: no existe\n");
    }
}

/* copy src dst */
void cmd_copy(int dir_idx, char* src, char* dst){
    if(!src || !dst){ kputs("copy: faltan argumentos\n"); return; }
    int r = fs_copy_file(dir_idx, src, dst);
    if(r==0) kputs("copy: ok\n");
    else if(r==-1) kputs("copy: src no existe\n");
    else kputs("copy: error\n");
}

/* copy con <name> - lee desde consola hasta línea con "." sola */
void cmd_copy_con(int dir_idx, char* name){
    if(!name){ kputs("copy con: faltan argumentos\n"); return; }
    kputs("Escribe el contenido. Una línea con solo '.' termina.\n");
    char buf[FILE_DATA_SIZE];
    int pos = 0;
    char line[256];
    for(;;){
        read_line(line, sizeof(line));
        /* si línea es "." -> terminar */
        if(line[0]=='.' && line[1]==0) break;
        /* guardar línea + newline */
        for(int i=0; line[i]; i++){
            if(pos < FILE_DATA_SIZE-1) buf[pos++] = line[i];
        }
        if(pos < FILE_DATA_SIZE-1) buf[pos++] = '\n';
    }
    buf[pos]=0;
    int r = fs_write_file_from_buffer(dir_idx, name, buf, pos);
    if(r==0) kputs("copy con: ok\n"); else kputs("copy con: error\n");
}

/* help */
void cmd_help(){
    kputs("Comandos: mkdir cd ls pwd copy copy con help clear\n");
}

/* clear */
void cmd_clear(){
    clear_screen();
}

/* parse y ejecutar */
void handle_command(char* line){
    char* argv[8];
    int argc = tokenize(line, argv, 8);
    if(argc == 0) return;
    if(strcmp(argv[0], "pwd")==0) cmd_pwd();
    else if(strcmp(argv[0], "ls")==0) cmd_ls();
    else if(strcmp(argv[0], "mkdir")==0) cmd_mkdir(argv[1]);
    else if(strcmp(argv[0], "cd")==0) cmd_cd(argv[1]);
    else if(strcmp(argv[0], "copy")==0){
        if(argc >= 3){
            if(strcmp(argv[1], "con")==0){
                /* copy con name - special */
                cmd_copy_con(cwd_index, argv[2]);
            } else {
                cmd_copy(cwd_index, argv[1], argv[2]);
            }
        } else {
            kputs("copy: uso: copy <src> <dst>  o  copy con <name>\n");
        }
    } else if(strcmp(argv[0], "help")==0) cmd_help();
    else if(strcmp(argv[0], "clear")==0) cmd_clear();
    else {
        kputs("Comando no reconocido\n");
    }
}

/* ---- kernel_main: punto de entrada ---- */
void kernel_main(){
    clear_screen();
    kputs("Mini-OS educativo - comandos: mkdir cd ls pwd copy 'copy con' help clear\n");
    fs_init();
    for(;;){
        kputs("> ");
        char line[128];
        read_line(line, sizeof(line));
        handle_command(line);
    }
}

/* ---- necesitamos strlen y strcmp básicos (no usaremos libc) ---- */
size_t strlen(const char* s){
    size_t i=0; while(s[i]) i++; return i;
}

int strcmp(const char* a, const char* b){
    int i=0;
    while(a[i] || b[i]){
        if(a[i] != b[i]) return (unsigned char)a[i] - (unsigned char)b[i];
        i++;
    }
    return 0;
}
