MAIN := jcclox

SRC_DIR := ./src
INC_DIR := ./inc
BLD_DIR := ./build

CC := gcc
CFLAGS := -Wall -Wextra -Wpedantic -I$(INC_DIR)

SRC = $(wildcard $(SRC_DIR)/*.c)
INC = $(wildcard $(INC_DIR)/*.h)
OBJ = $(patsubst $(SRC_DIR)/%.c,$(BLD_DIR)/%.o,$(SRC))

.PHONY: all run release ccmds clean

all: $(BLD_DIR)/$(MAIN)

$(BLD_DIR)/$(MAIN): $(OBJ)
	$(CC) $(CFLAGS) -o $@ $(OBJ)

$(BLD_DIR)/%.o: $(SRC_DIR)/%.c $(INC) | $(BLD_DIR)
	$(CC) $(CFLAGS) -o $@ -c $<

$(BLD_DIR):
	mkdir -p $@

run: all
	./build/jcclox

release: CFLAGS += -O3
release: all

# Create compilation commands for clang
ccmds:
	@bear -- $(MAKE) clean all

# Remove build artefacts
clean:
	rm -fr $(BLD_DIR)
