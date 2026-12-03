# ==============================================================================
# Makefile - Simulador de Sistema Operacional & CPU RISC 16-bits (Integração)
# Integra o Loader (clock-loader) com a CPU modular (RegisterBank/ULA/UC).
# ==============================================================================

# Compilador e Flags
CXX       := g++
CXXFLAGS  := -std=c++17 -Wall -Wextra -Wpedantic -O2 -I. -Isrc
LDFLAGS   :=

# Diretórios
SRC_DIR     := src
CPU_DIR     := $(SRC_DIR)/cpu
REG_DIR     := $(CPU_DIR)/registers
ULA_DIR     := $(CPU_DIR)/ula
CONTROL_DIR := $(CPU_DIR)/control
LOADER_DIR  := loader
TESTS_DIR   := src/cpu/test
BUILD_DIR   := build

# Executável principal
TARGET    := simulador

# Fontes dos módulos (excluindo main.cpp)
COMMON_SRCS := \
    $(SRC_DIR)/so.cpp \
    $(SRC_DIR)/kernel.cpp \
    $(SRC_DIR)/scheduler.cpp \
    $(SRC_DIR)/config.cpp \
    $(SRC_DIR)/memory.cpp \
    $(SRC_DIR)/mmu.cpp \
    $(CONTROL_DIR)/control_unit.cpp \
    $(CPU_DIR)/cpu.cpp \
    $(REG_DIR)/register_bank.cpp \
    $(REG_DIR)/register_table.cpp \
    $(ULA_DIR)/ula.cpp \
    $(LOADER_DIR)/batch_manager.cpp \
    $(LOADER_DIR)/clock_core.cpp \
    $(LOADER_DIR)/metrics.cpp \
    $(LOADER_DIR)/parser.cpp \
    $(LOADER_DIR)/ram_loader.cpp \
    $(LOADER_DIR)/reporter.cpp \
    $(LOADER_DIR)/coletor.cpp

# Objetos correspondentes em build/
COMMON_OBJS := $(patsubst %.cpp, $(BUILD_DIR)/%.o, $(COMMON_SRCS))
MAIN_OBJ    := $(BUILD_DIR)/main.o

# Objetos específicos para testes
TEST_ULA_BIN     := $(BUILD_DIR)/test_ula
TEST_REG_BIN     := $(BUILD_DIR)/test_registers
TEST_CPU_BIN     := $(BUILD_DIR)/test_cpu
TEST_CONTROL_BIN := $(BUILD_DIR)/test_control_unit
TEST_MEM_BIN     := $(BUILD_DIR)/test_memoria
TEST_CPU_MEM_BIN := $(BUILD_DIR)/test_cpu_memoria
TEST_MULTICORE_BIN := $(BUILD_DIR)/test_multicore
TEST_METRICAS_BIN  := $(BUILD_DIR)/test_metricas
TEST_MMU_BIN       := $(BUILD_DIR)/test_mmu
TEST_SCHEDULER_BIN := $(BUILD_DIR)/test_scheduler

.PHONY: all run test test_ula test_registers test_cpu test_control_unit test_memoria test_cpu_memoria test_multicore test_metricas test_mmu test_scheduler experimento_e4 validar_lotes benchmark graficos checar_graficos artigo clean help

# Target padrão
all: $(TARGET)

# ------------------------------------------------------------------------------
# Regra de Ligação do Executável Principal
# ------------------------------------------------------------------------------
$(TARGET): $(MAIN_OBJ) $(COMMON_OBJS)
	@echo "==> Ligando executável: $@"
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS)
	@echo "==> Compilação concluída com sucesso: ./$(TARGET)"

# ------------------------------------------------------------------------------
# Regra Genérica para Objetos C++ (.cpp -> .o)
# ------------------------------------------------------------------------------
$(BUILD_DIR)/%.o: %.cpp
	@mkdir -p $(dir $@)
	@echo "==> Compilando: $<"
	$(CXX) $(CXXFLAGS) -c $< -o $@

# ------------------------------------------------------------------------------
# Execução do Simulador (lote com os jobs padrão de tests/)
# ------------------------------------------------------------------------------
run: $(TARGET)
	@echo "==> Executando $(TARGET)..."
	@./$(TARGET)

# ------------------------------------------------------------------------------
# Testes Automatizados (suítes unitárias da CPU modular)
# ------------------------------------------------------------------------------
$(TEST_ULA_BIN): $(BUILD_DIR)/$(TESTS_DIR)/test_ula.o $(BUILD_DIR)/$(ULA_DIR)/ula.o
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $^ -o $@

$(TEST_REG_BIN): $(BUILD_DIR)/$(TESTS_DIR)/test_registers.o $(BUILD_DIR)/$(REG_DIR)/register_bank.o $(BUILD_DIR)/$(REG_DIR)/register_table.o
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $^ -o $@

$(TEST_CPU_BIN): $(BUILD_DIR)/$(TESTS_DIR)/test_cpu_integration.o $(COMMON_OBJS)
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $^ -o $@

$(TEST_CONTROL_BIN): $(BUILD_DIR)/$(TESTS_DIR)/test_control_unit.o \
                      $(BUILD_DIR)/$(CONTROL_DIR)/control_unit.o \
                      $(BUILD_DIR)/$(SRC_DIR)/memory.o \
                      $(BUILD_DIR)/$(REG_DIR)/register_bank.o \
                      $(BUILD_DIR)/$(ULA_DIR)/ula.o
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $^ -o $@

$(TEST_MEM_BIN): $(BUILD_DIR)/tests/teste_memoria.o $(BUILD_DIR)/$(SRC_DIR)/memory.o
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $^ -o $@

$(TEST_CPU_MEM_BIN): $(BUILD_DIR)/tests/teste_cpu_memoria.o \
                      $(BUILD_DIR)/$(SRC_DIR)/memory.o \
                      $(BUILD_DIR)/$(CPU_DIR)/cpu.o \
                      $(BUILD_DIR)/$(CONTROL_DIR)/control_unit.o \
                      $(BUILD_DIR)/$(REG_DIR)/register_bank.o \
                      $(BUILD_DIR)/$(REG_DIR)/register_table.o \
                      $(BUILD_DIR)/$(ULA_DIR)/ula.o
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $^ -o $@

test_ula: $(TEST_ULA_BIN)
	@echo ""
	@echo "--- Executando Testes da ULA ---"
	@./$(TEST_ULA_BIN)

test_registers: $(TEST_REG_BIN)
	@echo ""
	@echo "--- Executando Testes dos Registradores ---"
	@./$(TEST_REG_BIN)

test_cpu: $(TEST_CPU_BIN)
	@echo ""
	@echo "--- Executando Teste de Integração da CPU ---"
	@./$(TEST_CPU_BIN)

test_control_unit: $(TEST_CONTROL_BIN)
	@echo ""
	@echo "--- Executando Testes da Unidade de Controle ---"
	@./$(TEST_CONTROL_BIN)

test_memoria: $(TEST_MEM_BIN)
	@echo ""
	@echo "--- Executando Testes de Memoria ---"
	@./$(TEST_MEM_BIN)

test_cpu_memoria: $(TEST_CPU_MEM_BIN)
	@echo ""
	@echo "--- Executando Testes CPU + Memoria ---"
	@./$(TEST_CPU_MEM_BIN)

$(TEST_MULTICORE_BIN): tests/teste_multicore.cpp $(COMMON_OBJS)
	@mkdir -p $(BUILD_DIR)/tests
	@echo "==> Compilando: $<"
	$(CXX) $(CXXFLAGS) -c $< -o $(BUILD_DIR)/tests/teste_multicore.o
	$(CXX) $(CXXFLAGS) $(BUILD_DIR)/tests/teste_multicore.o $(COMMON_OBJS) -o $@

test_multicore: $(TEST_MULTICORE_BIN)
	@echo ""
	@echo "--- Executando Testes Multicore & Baseline ---"
	@./$(TEST_MULTICORE_BIN)

$(TEST_METRICAS_BIN): tests/teste_metricas.cpp $(COMMON_OBJS)
	@mkdir -p $(BUILD_DIR)/tests
	@echo "==> Compilando: $<"
	$(CXX) $(CXXFLAGS) -c $< -o $(BUILD_DIR)/tests/teste_metricas.o
	$(CXX) $(CXXFLAGS) $(BUILD_DIR)/tests/teste_metricas.o $(COMMON_OBJS) -o $@

test_metricas: $(TEST_METRICAS_BIN)
	@echo ""
	@echo "--- Executando Testes de Metricas ---"
	@./$(TEST_METRICAS_BIN)

$(TEST_MMU_BIN): tests/test_mmu.cpp $(COMMON_OBJS)
	@mkdir -p $(BUILD_DIR)/tests
	@echo "==> Compilando: $<"
	$(CXX) $(CXXFLAGS) -c $< -o $(BUILD_DIR)/tests/test_mmu.o
	$(CXX) $(CXXFLAGS) $(BUILD_DIR)/tests/test_mmu.o $(COMMON_OBJS) -o $@

test_mmu: $(TEST_MMU_BIN)
	@echo ""
	@echo "--- Executando Testes da MMU (Paginacao FIFO/LRU) ---"
	@./$(TEST_MMU_BIN)

$(TEST_SCHEDULER_BIN): tests/test_scheduler.cpp $(COMMON_OBJS)
	@mkdir -p $(BUILD_DIR)/tests
	@echo "==> Compilando: $<"
	$(CXX) $(CXXFLAGS) -c $< -o $(BUILD_DIR)/tests/test_scheduler.o
	$(CXX) $(CXXFLAGS) $(BUILD_DIR)/tests/test_scheduler.o $(COMMON_OBJS) -o $@

test_scheduler: $(TEST_SCHEDULER_BIN)
	@echo ""
	@echo "--- Executando Testes do Escalonador (4 Politicas x 2 Modos) ---"
	@./$(TEST_SCHEDULER_BIN)

# Experimento E4: faltas x molduras (FIFO vs LRU vs OPT de Belady)
experimento_e4: $(TARGET)
	@tr -d '\r' < scripts/experimento_e4.sh | bash

# Confere os 30 jobs de tests/lotes/ contra o simulador (instrucoes executadas esperadas)
validar_lotes: $(TARGET)
	@python3 scripts/validar_lotes.py $(ARGS)

# Bateria completa (E1, E2, E3, E5, baseline v1, E4) + figuras em output/graficos/.
# O 'tr' remove CRLF caso o script tenha sido baixado com fim de linha do Windows.
PYTHON_GRAFICOS := $(shell if python3 -c "import matplotlib, seaborn, pandas, numpy" >/dev/null 2>&1; then echo python3; elif [ -x "/mnt/c/Users/jao/AppData/Local/Python/bin/python.exe" ]; then echo "/mnt/c/Users/jao/AppData/Local/Python/bin/python.exe"; else echo python3; fi)

benchmark: $(TARGET) checar_graficos
	@mkdir -p $(BUILD_DIR)
	@tr -d '\r' < scripts/benchmark.sh > $(BUILD_DIR)/benchmark.run.sh
	@bash $(BUILD_DIR)/benchmark.run.sh
	@"$(PYTHON_GRAFICOS)" scripts/gerar_graficos.py

# Falha cedo (antes dos benchmarks) se faltar alguma biblioteca dos graficos
checar_graficos:
	@"$(PYTHON_GRAFICOS)" -c "import matplotlib, seaborn, pandas, numpy" 2>/dev/null || { \
		echo "[ERRO] Faltam bibliotecas Python para os graficos (matplotlib, seaborn, pandas, numpy)."; \
		echo "  Opcao 1: sudo apt install python3-matplotlib python3-seaborn python3-pandas python3-numpy"; \
		echo "  Opcao 2: python3 -m venv .venv && . .venv/bin/activate && pip install -r scripts/requirements.txt"; \
		echo "  (depois de ativar o venv, rode 'make benchmark' no mesmo terminal)"; \
		exit 1; }

# Só regenera as figuras a partir de output/benchmarks e output/experimento_e4
graficos: checar_graficos
	@"$(PYTHON_GRAFICOS)" scripts/gerar_graficos.py

# Executa todos os testes
test: test_registers test_ula test_control_unit test_cpu test_memoria test_cpu_memoria test_multicore test_metricas test_mmu test_scheduler
	@echo ""
	@echo "=========================================="
	@echo "  TODOS OS TESTES PASSARAM COM SUCESSO!   "
	@echo "=========================================="

# ------------------------------------------------------------------------------
# Compilação do Artigo Científico IEEE (salva PDF na raiz e em artigo/)
# ------------------------------------------------------------------------------
artigo:
	@echo "==> Compilando artigo científico IEEE (artigo/artigo.tex)..."
	@if command -v pdflatex >/dev/null 2>&1 && command -v bibtex >/dev/null 2>&1; then \
		(cd artigo && pdflatex -interaction=nonstopmode artigo.tex && bibtex artigo && pdflatex -interaction=nonstopmode artigo.tex && pdflatex -interaction=nonstopmode artigo.tex && cd .. && cp artigo/artigo.pdf ./artigo.pdf); \
	elif command -v tectonic >/dev/null 2>&1; then \
		(cd artigo && tectonic artigo.tex && cd .. && cp artigo/artigo.pdf ./artigo.pdf); \
	elif [ -x "/mnt/c/Users/jao/.local/bin/tectonic.exe" ]; then \
		(cd artigo && /mnt/c/Users/jao/.local/bin/tectonic.exe artigo.tex && cd .. && cp artigo/artigo.pdf ./artigo.pdf); \
	elif [ -f artigo/typst ]; then \
		./artigo/typst compile artigo/artigo.typ artigo.pdf; \
	elif command -v typst >/dev/null 2>&1; then \
		typst compile artigo/artigo.typ artigo.pdf; \
	else \
		echo "Erro: nem pdflatex, tectonic nem typst foram encontrados para compilar o artigo."; exit 1; \
	fi
	@cp -f artigo.pdf artigo/artigo.pdf 2>/dev/null || true
	@echo "==> Artigo gerado com sucesso: ./artigo.pdf"

# ------------------------------------------------------------------------------
# Limpeza
# ------------------------------------------------------------------------------
clean:
	@echo "==> Limpando arquivos de build..."
	rm -rf $(BUILD_DIR) $(TARGET) output.dat log output
	@echo "==> Limpeza concluída."

# ------------------------------------------------------------------------------
# Ajuda
# ------------------------------------------------------------------------------
help:
	@echo "Comandos disponíveis no Makefile:"
	@echo "  make                - Compila o simulador (loader + CPU modular)"
	@echo "  make run            - Compila e executa o lote de jobs padrão"
	@echo "  make test           - Compila e executa todas as suítes de teste"
	@echo "  make test_ula       - Executa apenas os testes unitários da ULA"
	@echo "  make test_registers - Executa apenas os testes dos Registradores"
	@echo "  make test_control_unit - Executa apenas os testes da Unidade de Controle"
	@echo "  make test_cpu       - Executa o teste de integração da CPU"
	@echo "  make test_memoria   - Executa os testes unitários de Memória"
	@echo "  make test_cpu_memoria - Executa os testes de integração CPU + Memória"
	@echo "  make test_multicore - Executa os testes multicore e baseline"
	@echo "  make test_metricas  - Executa os testes de metricas e exportacao CSV"
	@echo "  make test_mmu       - Executa os testes da MMU (paginacao, FIFO, LRU, write-back)"
	@echo "  make test_scheduler - Executa os testes do Escalonador (4 politicas x 2 modos)"
	@echo "  make experimento_e4 - Roda o Experimento E4 (faltas x molduras, FIFO/LRU/OPT)"
	@echo "  make validar_lotes  - Confere os lotes de tests/lotes/ contra o simulador"
	@echo "  make benchmark      - Roda E1/E2/E3/E5 + baseline v1 + E4 e gera os graficos (output/graficos/)"
	@echo "  make graficos       - So regenera as figuras (E1-E5) a partir dos resultados existentes"
	@echo "  make artigo         - Compila o artigo IEEE e salva ./artigo.pdf na raiz"
	@echo "  make clean          - Remove os binários e diretório de build"
	@echo "  make help           - Exibe esta mensagem de ajuda"