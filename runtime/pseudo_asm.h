#ifndef COPT_PSEUDO_ASM_H
#define COPT_PSEUDO_ASM_H

/*
 * Псевдоассемблер для сгенерированного кода.
 *
 * r[0..15] — виртуальные регистры. sp/bp — указатели стека и кадра.
 * Все операции сгенерированной программы выражаются этими макросами.
 */

typedef unsigned long uint64_t;
typedef unsigned long uintptr_t;
typedef unsigned char uint8_t;

extern uint64_t r[16];
extern uint64_t sp;
extern uint64_t bp;
extern uint8_t vm_stack[1048576];

void vm_init(void);
void copt_printi(void);
void copt_prints(void);

int open(const char *path, int flags, int mode);
long read(int fd, void *buffer, unsigned long size);
long write(int fd, const void *buffer, unsigned long size);
int close(int fd);
void *malloc(unsigned long size);
void free(void *pointer);

/* Пересылки и арифметика. */
#define MOV(dst, src) ((dst) = (src))
#define MOVI(dst, value) ((dst) = (uint64_t)(value))
#define ADD(dst, a, b) ((dst) = (a) + (b))
#define SUB(dst, a, b) ((dst) = (a) - (b))
#define MUL(dst, a, b) ((dst) = (a) * (b))
#define DIV(dst, a, b) ((dst) = (a) / (b))
#define REM(dst, a, b) ((dst) = (a) % (b))
#define AND(dst, a, b) ((dst) = (a) & (b))
#define OR(dst, a, b) ((dst) = (a) | (b))
#define XOR(dst, a, b) ((dst) = (a) ^ (b))
#define SHL(dst, a, b) ((dst) = (a) << (b))
#define SHR(dst, a, b) ((dst) = (a) >> (b))
#define NEG(dst, a) ((dst) = (uint64_t)(-(long)(a)))
#define NOT(dst, a) ((dst) = ~(a))
#define LNOT(dst, a) ((dst) = ((a) == 0))

/* Сравнения: результат 0 или 1. */
#define CMP_EQ(dst, a, b) ((dst) = ((a) == (b)))
#define CMP_NE(dst, a, b) ((dst) = ((a) != (b)))
#define CMP_LT(dst, a, b) ((dst) = ((a) < (b)))
#define CMP_LE(dst, a, b) ((dst) = ((a) <= (b)))
#define CMP_GT(dst, a, b) ((dst) = ((a) > (b)))
#define CMP_GE(dst, a, b) ((dst) = ((a) >= (b)))

/* Адреса и память. */
#define LEA(dst, base, offset) ((dst) = (uint64_t)((base) + (uint64_t)(offset)))
#define LOAD(dst, address) \
  ((dst) = *(uint64_t *)(uintptr_t)(address))
#define STORE(address, src) \
  (*(uint64_t *)(uintptr_t)(address) = (uint64_t)(src))
#define LOAD_GLOBAL(dst, symbol) ((dst) = (uint64_t)(symbol))
#define LEA_GLOBAL(dst, symbol) \
  ((dst) = (uint64_t)(uintptr_t) & (symbol))
#define LEA_FN(dst, symbol) ((dst) = (uint64_t)(uintptr_t)(symbol))

/* Метки и переходы. */
#define LABEL(name) name:
#define JMP(name) goto name
#define BRANCH(condition, name) \
  do { \
    if (condition) \
      goto name; \
  } while (0)

/* Стек и кадр. */
#define PUSH(value) \
  do { \
    STORE(sp, (value)); \
    sp = sp + 8; \
  } while (0)
#define ENTER(nargs, locals) \
  do { \
    bp = sp - (uint64_t)(nargs) * 8; \
    sp = bp + (uint64_t)(nargs) * 8 + (uint64_t)(locals); \
  } while (0)
#define ENTER_MAIN(locals) \
  do { \
    bp = sp; \
    sp = bp + (uint64_t)(locals); \
  } while (0)
#define VM_RET() \
  do { \
    sp = bp; \
    return; \
  } while (0)
#define VM_RET_FRAME() \
  do { \
    LEA(r[1], bp, -8); \
    LOAD(bp, r[1]); \
    MOV(sp, r[1]); \
    return; \
  } while (0)
#define UNREACHABLE() \
  do { \
    for (;;) { \
    } \
  } while (0)

/* Вызовы: все функции имеют сигнатуру void f(void). */
#define CALL(name) (name)()
#define CALLR(register_value) \
  (((void (*)(void))(uintptr_t)(register_value))())

/* Обёртки над системными вызовами и аллокатором. */
#define VM_OPEN(path, flags, mode) \
  open((const char *)(uintptr_t)(path), (int)(flags), (int)(mode))
#define VM_READ(fd, buffer, size) \
  read((int)(fd), (void *)(uintptr_t)(buffer), (unsigned long)(size))
#define VM_WRITE(fd, buffer, size) \
  write((int)(fd), (const void *)(uintptr_t)(buffer), (unsigned long)(size))
#define VM_CLOSE(fd) close((int)(fd))
#define VM_MALLOC(size) malloc((unsigned long)(size))
#define VM_FREE(pointer) free((void *)(uintptr_t)(pointer))

/* Точка входа: argc/argv превращаются в r[0]/r[1]. */
#define VM_MAIN(entry) \
  int main(int argc, char **argv) { \
    vm_init(); \
    r[0] = (uint64_t)argc; \
    r[1] = (uint64_t)(uintptr_t)argv; \
    entry(); \
    return (int)r[0]; \
  }

#endif
