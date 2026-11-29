CC = clang
CFLAGS = -std=c11 -Wall -Wextra -O2 -pipe -fPIC -Iinclude
LDFLAGS = -shared
TARGET = libheapviz.so
CLI_TARGET = heapviz

SRC_DIR = src
OBJ_DIR = build

SOURCES = $(SRC_DIR)/core.c \
          $(SRC_DIR)/dwarf.c \
          $(SRC_DIR)/vmcore.c \
          $(SRC_DIR)/glibc/arena.c \
          $(SRC_DIR)/jemalloc/arena.c \
          $(SRC_DIR)/slab/cache.c \
          $(SRC_DIR)/stats.c \
          $(SRC_DIR)/output/json.c \
          $(SRC_DIR)/output/graphml.c \
          $(SRC_DIR)/output/summary.c

CLI_SOURCES = $(SRC_DIR)/cli.c
TEST_SOURCES = $(TEST_DIR)/test_heap_states.c

OBJECTS = $(SOURCES:$(SRC_DIR)/%.c=$(OBJ_DIR)/%.o)
CLI_OBJECTS = $(CLI_SOURCES:$(SRC_DIR)/%.c=$(OBJ_DIR)/%.o)
TEST_OBJECTS = $(TEST_SOURCES:$(TEST_DIR)/%.c=$(OBJ_DIR)/%.o)

TEST_BIN = test_heap_states

.PHONY: all static cli test test-build clean install

all: $(TARGET) cli

$(TARGET): $(OBJECTS)
	@mkdir -p $(@D)
	$(CC) $(LDFLAGS) -o $@ $^

$(OBJ_DIR)/%.o: $(SRC_DIR)/%.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@

cli: $(CLI_TARGET)

$(CLI_TARGET): $(TARGET) $(CLI_OBJECTS)
	$(CC) -o $@ $(CLI_OBJECTS) -L. -lheapviz -Wl,-rpath='$ORIGIN'

$(TEST_BIN): $(TARGET) $(TEST_OBJECTS)
	$(CC) -o $@ $(TEST_OBJECTS) -L. -lheapviz -Wl,-rpath='$ORIGIN' -lpthread

static: CFLAGS += -DHEAPVIZ_STATIC
static: LDFLAGS =
static: $(OBJECTS)
	ar rcs libheapviz.a $^

test-build: $(TEST_BIN)

test: test-build
	@echo "Running tests..."
	@cd test && ../test/run_tests.sh
	@cd test && python3 ../test/validate.py basic_arena
	@cd test && python3 ../test/validate.py thread_arenas
	@cd test && python3 ../test/validate.py mmap_regions

clean:
	rm -rf $(OBJ_DIR) $(TARGET) libheapviz.a $(CLI_TARGET) $(TEST_BIN)

install: all
	install -d $(DESTDIR)/usr/local/lib
	install -m 755 $(TARGET) $(DESTDIR)/usr/local/lib/
	install -d $(DESTDIR)/usr/local/include
	install -m 644 include/heapviz.h $(DESTDIR)/usr/local/include/
	install -d $(DESTDIR)/usr/local/bin
	install -m 755 $(CLI_TARGET) $(DESTDIR)/usr/local/bin/

# Development targets
format:
	clang-format -i include/heapviz.h src/**/*.c

check:
	cppcheck --enable=all --std=c11 -Iinclude src/

# Debug build
debug: CFLAGS += -g -O0 -DDEBUG
debug: all

# AddressSanitizer
asan: CFLAGS += -fsanitize=address -g -O1
asan: LDFLAGS += -fsanitize=address
asan: all