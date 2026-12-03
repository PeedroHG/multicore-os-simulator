# Simulador de Arquitetura Multicore RISC 16-bits

Simulador determinístico de sistema operacional e arquitetura multicore em **C++17**, desenvolvido para a disciplina de Sistemas Operacionais (DECOM-DV / CEFET-MG). O projeto estende o simulador *single-core* original (`v1-baseline`) com execução em passo sincronizado (*lockstep*) sobre $n$ núcleos, memória virtual paginada sob demanda (modelo Tanenbaum), quatro políticas de escalonamento em modos não-preemptivo e preemptivo e coleta formal de métricas.

## Arquitetura e funcionalidades

- **CPU RISC de 16 bits:** 8 registradores gerais (`R0`–`R7`), `PC` lógico inicializado em `0x000`, `IR`, `RegisterBank`, `ULA` e `ControlUnit` desacoplada da memória física.
- **Kernel *Lockstep* (`src/kernel.*`):** coordena $n$ núcleos (`--cores`) com relógio central único (`tickGlobal`), salvamento e restauração de contexto (`CPUContext` no `PCB`), custo configurável de troca de contexto (`--custo-troca`, padrão `5` ciclos) e proteção contra laços infinitos.
- **Gerenciamento de Memória (`src/mmu.*`, `src/defines.hpp`, `src/memory.*`):**
  - Memória principal unificada de `65.536` palavras de 16 bits (`512` palavras / `32` molduras reservadas ao SO).
  - Endereçamento lógico de 12 bits (`[11:4]` página de 8 bits | `[3:0]` deslocamento de 4 bits; páginas de 16 palavras) e físico de 16 bits (`[15:4]` moldura de 12 bits | `[3:0]` deslocamento).
  - Paginação sob demanda com Disco Virtual por processo, *dirty bit* com *write-back*, detecção de `SEGFAULT` acima de `0x0FFF`, penalidade de falta configurável (`--penalidade-falta`, padrão `50` ciclos + `50` no *write-back*) e políticas globais **FIFO** e **LRU** exato.
  - Exportação de rastro (`referencias_memoria.csv`) para comparação offline com o algoritmo ótimo de Belady (`scripts/opt_belady.py`).
- **Escalonamento (`src/scheduler.*`):**
  - Lote fechado: todos os programas são carregados do disco em `t = 0`; admissões posteriores lançam erro lógico.
  - Políticas **FCFS**, **SJN** (com **SRTF** no modo preemptivo), **Round Robin (`rr`)** e **Prioridade (`prio`)** com *Round Robin* por faixa e envelhecimento (*aging*).
  - Modos **não-preemptivo (`np`)** e **preemptivo (`p`)** com *quantum* de execução efetiva (`--quantum`).
  - Suporte às diretivas `.priority N` (maior valor = maior prioridade) e `.estimate N`, além do modo de perfilamento (`--perfil`).
- **Métricas e Logs (`loader/metrics.*`, `loader/coletor.*`, `loader/reporter.*`):**
  - Gera `processos.csv`, `nucleos.csv`, `resumo.csv`, `timeline.csv`, `memoria.csv`, `referencias_memoria.csv` e `execucao.log` no diretório passado em `--saida`.
  - Calcula Tempo Médio de Espera (TME), Tempo Médio de Retorno (TMR), *makespan*, utilização média e útil da CPU, eficiência por núcleo, *throughput*, *speedup* e verificação automática de consistência.

## Estrutura do projeto

```text
.
├── artigo/          # Artigo científico no template IEEEtran (LaTeX + figuras/tabelas)
├── artigo.pdf       # Versão compilada do artigo científico
├── docs/            # Documentação e manual da máquina Assembly RISC 16-bits
├── loader/          # Parser de jobs/diretivas, RAMLoader, coletor, métricas e reporter
├── scripts/         # Geração/validação de lotes, benchmarks E1-E5, OPT de Belady e gráficos
├── src/
│   ├── cpu/         # CPU, ControlUnit, ULA, RegisterBank e testes unitários da CPU
│   ├── config.*     # Parser da linha de comando (CLI)
│   ├── defines.hpp  # Opcodes, constantes de RAM e funções de fatiamento de bits da MMU
│   ├── kernel.*     # Kernel multicore em lockstep
│   ├── memory.*     # RAM física (64K palavras) e acesso legado
│   ├── mmu.*        # MMU paginada sob demanda (FIFO / LRU) e MMUProvisoria
│   ├── pcb.hpp      # Process Control Block e entradas da tabela de páginas
│   └── scheduler.*  # Políticas de escalonamento e aging
├── tests/           # Suítes de teste (MMU, escalonador, métricas, multicore) e lotes
├── main.cpp         # Ponto de entrada do simulador e modo --perfil
└── Makefile         # Compilação, testes, validação de lotes, benchmarks e artigo
```

## Instruções da ISA e diretivas de job

| Instrução | Opcode | Descrição |
| :--- | :---: | :--- |
| `LOAD` | `0x1` | Carrega dado da memória para registrador |
| `ADD` | `0x2` | Soma entre registradores |
| `STORE` | `0x3` | Armazena registrador na memória |
| `SUB` | `0x4` | Subtração entre registradores |
| `AND` | `0x5` | AND bit a bit |
| `OR` | `0x6` | OR bit a bit |
| `BEQ` | `0x7` | Desvio condicional se registradores forem iguais |
| `JUMP` | `0x8` | Salto incondicional (12 bits) |
| `HALT` | `0xF` | Encerra o processo |

Diretivas suportadas nos arquivos `.txt` de programas: `.text`, `.data`, `.priority N` e `.estimate N`. Consulte [docs/SO_ManualAssembly.pdf](docs/SO_ManualAssembly.pdf) para detalhes da codificação.

## Compilação e uso

Requisitos: `g++` com suporte a C++17 e GNU Make (para os gráficos: Python 3 com `pip install -r scripts/requirements.txt`; para o artigo: `pdflatex` e `bibtex`).

```bash
make                # Compila ./simulador
make run            # Compila e executa o lote de jobs padrão
make test           # Compila e executa todas as 10 suítes de teste
make validar_lotes  # Valida os 30 jobs de tests/lotes/ contra perfil_esperado.csv
make clean          # Remove binários e arquivos temporários de build/saída
```

Exemplo de execução direta:

```bash
./simulador --cores 4 --politica rr --modo p --quantum 10 --substituicao lru --molduras 16 --saida output/ex tests/lotes/cpu_bound/*.txt
```

### Opções da CLI

| Opção | Padrão | Descrição |
| :--- | :---: | :--- |
| `--cores <N>` | `4` | Número de núcleos de CPU |
| `--politica <alg>` | `fcfs` | Algoritmo: `fcfs`, `sjn`, `rr`, `prio` |
| `--modo <np\|p>` | `np` | Não-preemptivo (`np`) ou preemptivo (`p`) |
| `--quantum <Q>` | `10` | Fatia de tempo em ciclos de execução efetiva |
| `--substituicao <alg>` | `fifo` | Política da MMU: `fifo` ou `lru` |
| `--molduras <M>` | `16` | Molduras de usuário disponíveis na RAM (1 a 4064) |
| `--penalidade-falta <C>` | `50` | Latência de falta de página em ciclos |
| `--custo-troca <C>` | `5` | Sobrecarga de troca de contexto em ciclos |
| `--aging <C>` | `50` | Intervalo de envelhecimento na política `prio` |
| `--perfil` | — | Executa cada job isoladamente para sugerir `.estimate` |
| `--saida <dir>` | `output` | Diretório de saída para CSVs e `execucao.log` |

### Benchmarks e artigo científico

```bash
pip install -r scripts/requirements.txt
make benchmark      # Executa os experimentos E1-E5 + baseline v1 e gera figuras
make experimento_e4 # Executa apenas o Experimento E4 (FIFO vs LRU vs OPT)
make graficos       # Regenera as figuras a partir dos resultados salvos
make artigo         # Compila artigo/artigo.tex e salva ./artigo.pdf
```

## Equipe (DECOM-DV / CEFET-MG)

- Pedro Henrique Galvão
- João Paulo Cruz de Faria
- Igor Peixoto Rodrigues
- Otávio Hiratsuka
