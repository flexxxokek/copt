#include "pseudo_asm.h"

uint64_t r[16];
uint64_t sp;
uint64_t bp;
uint8_t vm_stack[1048576];

void vm_init(void) {
  sp = (uint64_t)(uintptr_t)vm_stack;
  bp = sp;
}

static unsigned long copt_strlen(const char *text) {
  unsigned long length = 0;
  while (text[length] != 0) {
    ++length;
  }
  return length;
}

static void copt_write_all(int fd, const char *data, unsigned long size) {
  while (size > 0) {
    long written = write(fd, data, size);
    if (written <= 0) {
      return;
    }
    data += written;
    size -= (unsigned long)written;
  }
}

void copt_printi(void) {
  uint64_t *frame = (uint64_t *)(uintptr_t)sp;
  uint64_t raw = frame[-1];
  bp = frame[-2];
  sp = (uint64_t)(uintptr_t)(frame - 2);

  long value = (long)raw;
  char buffer[32];
  int length = 0;
  int negative = 0;

  if (value < 0) {
    negative = 1;
    value = -value;
  }

  do {
    buffer[length] = (char)('0' + value % 10);
    ++length;
    value = value / 10;
  } while (value != 0);

  if (negative) {
    buffer[length] = '-';
    ++length;
  }

  for (int left = 0, right = length - 1; left < right; ++left, --right) {
    char temporary = buffer[left];
    buffer[left] = buffer[right];
    buffer[right] = temporary;
  }

  copt_write_all(1, buffer, (unsigned long)length);
}

void copt_prints(void) {
  uint64_t *frame = (uint64_t *)(uintptr_t)sp;
  const char *text = (const char *)(uintptr_t)frame[-1];
  bp = frame[-2];
  sp = (uint64_t)(uintptr_t)(frame - 2);
  copt_write_all(1, text, copt_strlen(text));
}
