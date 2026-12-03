// ============================================================================
// Suite de Testes Formais: Escalonador, Diretivas (.priority/.estimate),
// Preempcao, Aging, Oraculo SPT, Equivalencias e Invariantes Multicore + MMU
// ============================================================================

#include "../src/scheduler.hpp"
#include "../src/kernel.hpp"
#include "../src/mmu.hpp"
#include "../src/pcb.hpp"
#include "../loader/parser.hpp"
#include "../loader/coletor.hpp"
#include "../loader/metrics.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace {

int g_falhas = 0;
int g_checagens = 0;

#define CHECK(cond)                                                                     \
    do {                                                                                \
        ++g_checagens;                                                                  \
        if (!(cond)) {                                                                  \
            ++g_falhas;                                                                 \
            std::cerr << "  [FALHOU] " << __FILE__ << ":" << __LINE__ << " -> " #cond   \
                      << "\n";                                                          \
        }                                                                               \
    } while (0)

#define CHECK_MSG(cond, msg)                                                            \
    do {                                                                                \
        ++g_checagens;                                                                  \
        if (!(cond)) {                                                                  \
            ++g_falhas;                                                                 \
            std::cerr << "  [FALHOU] " << __FILE__ << ":" << __LINE__ << " -> " << msg  \
                      << "\n";                                                          \
        }                                                                               \
    } while (0)

bool perto(double a, double b, double eps = 1e-9) {
    return std::fabs(a - b) <= eps;
}

// Cria um JobData sintetico linear que executa exatamente `numInstrucoes`
// ciclos de CPU (N-1 instrucoes ADD R0,R0,R0 seguidas de HALT).
JobData criarJobLinear(int id, uint32_t numInstrucoes, int prio = 0, uint32_t est = 0) {
    JobData j;
    j.id = id;
    j.nomeArquivo = "sintetico_" + std::to_string(id) + ".txt";
    if (numInstrucoes == 0) {
        numInstrucoes = 1;
    }
    j.instrucoes.assign(numInstrucoes - 1, static_cast<uint16_t>(0x2000)); // ADD R0, R0, R0
    j.instrucoes.push_back(static_cast<uint16_t>(0xF000));                 // HALT
    j.prioridade = prio;
    j.estimativa = (est > 0) ? est : numInstrucoes;
    j.temPrioridade = (prio != 0);
    j.temEstimativa = true;
    return j;
}

const char* strPolitica(Politica p) {
    switch (p) {
        case Politica::FCFS:       return "fcfs";
        case Politica::SJN:        return "sjn";
        case Politica::RR:         return "rr";
        case Politica::PRIORIDADE: return "prio";
    }
    return "fcfs";
}

const char* strModo(Modo m) {
    return (m == Modo::PREEMPTIVO) ? "p" : "np";
}

struct SpecSintetico {
    int pid;
    uint32_t instrucoes;
    int prioridade;
    uint32_t estimativa;
};

ResultadoExecucao rodarSinteticos(const std::vector<SpecSintetico>& specs,
                                  int nucleos,
                                  Politica pol,
                                  Modo modo,
                                  uint32_t quantum = 10,
                                  uint32_t aging = 50,
                                  uint32_t custoTroca = 5,
                                  uint32_t molduras = 64,
                                  uint32_t penalidadeFalta = 0,
                                  std::vector<int>* prioridadesEfetivasFinais = nullptr) {
    MMU mmu(PoliticaSubstituicao::FIFO, molduras, penalidadeFalta);
    Kernel kernel(nucleos, custoTroca);
    kernel.conectarMMU(&mmu);
    kernel.configurarEscalonador(pol, modo, quantum, aging);

    for (const auto& s : specs) {
        JobData job = criarJobLinear(s.pid, s.instrucoes, s.prioridade, s.estimativa);
        auto pcb = std::make_unique<PCB>(s.pid, job.nomeArquivo, s.prioridade,
                                         s.estimativa > 0 ? s.estimativa : s.instrucoes);
        pcb->contexto.PC = 0x000;
        mmu.carregarProcesso(*pcb, job);
        kernel.admitirProcesso(std::move(pcb));
    }

    kernel.rodarSimulacao();

    if (prioridadesEfetivasFinais) {
        prioridadesEfetivasFinais->clear();
        for (const auto& p : kernel.getProcessos()) {
            prioridadesEfetivasFinais->push_back(p->prioridadeEfetiva);
        }
    }

    ConfigExperimento ce;
    ce.politica = strPolitica(pol);
    ce.modo = strModo(modo);
    ce.substituicao = "fifo";
    ce.nucleos = static_cast<uint32_t>(nucleos);
    ce.quantum = (modo == Modo::PREEMPTIVO) ? quantum : 0;
    ce.molduras = molduras;
    ce.penalidadeFalta = penalidadeFalta;
    ce.custoTroca = custoTroca;
    ce.aging = aging;

    return coletarResultado(kernel, mmu, ce);
}

struct SnapshotFinal {
    std::array<uint16_t, 8> regs{};
    std::vector<uint16_t> dados; // 256 primeiras palavras logicas
    uint32_t instrucoes = 0;
};

ResultadoExecucao rodarArquivosReais(const std::vector<std::string>& arquivos,
                                     int nucleos,
                                     Politica pol,
                                     Modo modo,
                                     uint32_t quantum = 10,
                                     uint32_t aging = 50,
                                     uint32_t custoTroca = 5,
                                     PoliticaSubstituicao subst = PoliticaSubstituicao::FIFO,
                                     uint32_t molduras = 16,
                                     uint32_t penalidadeFalta = 50,
                                     std::map<int, SnapshotFinal>* snapshotsOut = nullptr) {
    MMU mmu(subst, molduras, penalidadeFalta);
    Kernel kernel(nucleos, custoTroca);
    kernel.conectarMMU(&mmu);
    kernel.configurarEscalonador(pol, modo, quantum, aging);

    for (size_t i = 0; i < arquivos.size(); ++i) {
        JobData job;
        bool ok = JobParser::carregarArquivo(arquivos[i], job);
        CHECK_MSG(ok, "Falha ao carregar " + arquivos[i]);
        if (!ok) continue;

        int pid = static_cast<int>(i) + 1;
        int prio = job.temPrioridade ? job.prioridade : 0;
        uint32_t est = job.temEstimativa
                           ? job.estimativa
                           : static_cast<uint32_t>(job.instrucoes.size());

        auto pcb = std::make_unique<PCB>(pid, arquivos[i], prio, est);
        pcb->contexto.PC = 0x000;
        mmu.carregarProcesso(*pcb, job);
        kernel.admitirProcesso(std::move(pcb));
    }

    kernel.rodarSimulacao();

    if (snapshotsOut) {
        snapshotsOut->clear();
        for (const auto& p : kernel.getProcessos()) {
            SnapshotFinal snap;
            snap.regs = p->contexto.R;
            snap.instrucoes = p->instrucoesExecutadas;
            snap.dados.resize(256);
            for (uint16_t addr = 0; addr < 256; ++addr) {
                snap.dados[addr] = mmu.lerImagem(p->pid, addr);
            }
            (*snapshotsOut)[p->pid] = std::move(snap);
        }
    }

    ConfigExperimento ce;
    ce.politica = strPolitica(pol);
    ce.modo = strModo(modo);
    ce.substituicao = (subst == PoliticaSubstituicao::LRU) ? "lru" : "fifo";
    ce.nucleos = static_cast<uint32_t>(nucleos);
    ce.quantum = (modo == Modo::PREEMPTIVO) ? quantum : 0;
    ce.molduras = molduras;
    ce.penalidadeFalta = penalidadeFalta;
    ce.custoTroca = custoTroca;
    ce.aging = aging;

    return coletarResultado(kernel, mmu, ce);
}

std::vector<std::string> loteMistoArquivos() {
    return {
        "tests/lotes/misto/misto_01_curto_a.txt",
        "tests/lotes/misto/misto_02_cpu_longo.txt",
        "tests/lotes/misto/misto_03_mem_ciclo.txt",
        "tests/lotes/misto/misto_04_curto_b.txt",
        "tests/lotes/misto/misto_05_cpu_medio.txt",
        "tests/lotes/misto/misto_06_mem_quente.txt",
        "tests/lotes/misto/misto_07_cpu_curto.txt",
        "tests/lotes/misto/misto_08_mem_varredura.txt",
        "tests/lotes/misto/misto_09_cpu_cadeia.txt",
        "tests/lotes/misto/misto_10_mem_misto.txt"
    };
}

// ============================================================================
// 1. Parser de Diretivas (.priority e .estimate) & Helpers de Texto
// ============================================================================
void testarParserDiretivas() {
    std::cout << "[TEST 1] Parser de diretivas (.priority / .estimate) e conversores...\n";

    struct EsperadoMisto {
        const char* caminho;
        size_t instEstaticas;
        uint32_t estimativa;
        int prioridade;
    };

    const std::vector<EsperadoMisto> gabarito = {
        {"tests/lotes/misto/misto_01_curto_a.txt",       6,    6, 2},
        {"tests/lotes/misto/misto_02_cpu_longo.txt",    20, 2608, 8},
        {"tests/lotes/misto/misto_03_mem_ciclo.txt",    20,  463, 5},
        {"tests/lotes/misto/misto_04_curto_b.txt",       6,    6, 1},
        {"tests/lotes/misto/misto_05_cpu_medio.txt",    15,  648, 5},
        {"tests/lotes/misto/misto_06_mem_quente.txt",   18,  888, 3},
        {"tests/lotes/misto/misto_07_cpu_curto.txt",    13,   80, 9},
        {"tests/lotes/misto/misto_08_mem_varredura.txt",22,  338, 4},
        {"tests/lotes/misto/misto_09_cpu_cadeia.txt",   17, 1108, 7},
        {"tests/lotes/misto/misto_10_mem_misto.txt",    23,  728, 2},
    };

    for (const auto& esp : gabarito) {
        JobData j;
        CHECK_MSG(JobParser::carregarArquivo(esp.caminho, j), esp.caminho);
        CHECK(j.temPrioridade);
        CHECK(j.temEstimativa);
        CHECK(j.prioridade == esp.prioridade);
        CHECK(j.estimativa == esp.estimativa);
        CHECK(j.instrucoes.size() == esp.instEstaticas);
        CHECK(!j.variaveis.empty());
    }

    // Conferencia detalhada do conteudo hexadecimal e .data de misto_01_curto_a.txt
    {
        JobData j1;
        CHECK(JobParser::carregarArquivo("tests/lotes/misto/misto_01_curto_a.txt", j1));
        const std::vector<uint16_t> instEsp = {0x100A, 0x110B, 0x2201, 0x4321, 0x320C, 0xF000};
        CHECK(j1.instrucoes == instEsp);
        CHECK(j1.variaveis.size() == 3);
        if (j1.variaveis.size() == 3) {
            CHECK(j1.variaveis[0].first == 0x0A && j1.variaveis[0].second == 0x0007);
            CHECK(j1.variaveis[1].first == 0x0B && j1.variaveis[1].second == 0x0005);
            CHECK(j1.variaveis[2].first == 0x0C && j1.variaveis[2].second == 0x0000);
        }
    }

    // Job sem diretivas nao deve marcar temPrioridade / temEstimativa
    {
        JobData jCpu;
        CHECK(JobParser::carregarArquivo("tests/lotes/cpu_bound/cpu_01_soma.txt", jCpu));
        CHECK(!jCpu.temPrioridade);
        CHECK(!jCpu.temEstimativa);
        CHECK(jCpu.instrucoes.size() == 13);
    }

    // Rejeicao limpa de diretivas invalidas / malformadas
    const std::filesystem::path tmpDir =
        std::filesystem::temp_directory_path() / "test_scheduler_parser";
    std::filesystem::create_directories(tmpDir);

    auto testarArquivoTemp = [&](const std::string& nome, const std::string& conteudo,
                                 bool esperadoOk, int prioEsp = 0, uint32_t estEsp = 0) {
        const std::filesystem::path arq = tmpDir / nome;
        {
            std::ofstream out(arq);
            out << conteudo;
        }
        JobData j;
        bool ok = JobParser::carregarArquivo(arq.string(), j);
        CHECK_MSG(ok == esperadoOk, "Caso parser " + nome);
        if (ok && esperadoOk) {
            if (prioEsp != 0) CHECK(j.temPrioridade && j.prioridade == prioEsp);
            if (estEsp != 0) CHECK(j.temEstimativa && j.estimativa == estEsp);
        }
    };

    testarArquivoTemp("est_zero.txt", ".estimate 0\nF000\n", false);
    testarArquivoTemp("est_negativo.txt", ".estimate -5\nF000\n", false);
    testarArquivoTemp("dir_desconhecida.txt", ".foo 1\nF000\n", false);
    testarArquivoTemp("prio_sem_arg.txt", ".priority\nF000\n", false);
    testarArquivoTemp("est_sem_arg.txt", ".estimate\nF000\n", false);
    testarArquivoTemp("prio_nao_num.txt", ".priority abc\nF000\n", false);
    testarArquivoTemp("est_lixo.txt", ".estimate 12xyz\nF000\n", false);
    testarArquivoTemp("tokens_extras.txt", ".estimate 10 20\nF000\n", false);
    testarArquivoTemp("valido_comentarios.txt",
                      "  .priority 7 // comentario\n  .estimate 42 // ok\n2000\nF000\n",
                      true, 7, 42);

    // Verifica .priority 0 explicitamente (temPrioridade deve ser true e prioridade == 0)
    {
        const std::filesystem::path arqZero = tmpDir / "prio_zero.txt";
        {
            std::ofstream out(arqZero);
            out << ".priority 0\n.estimate 2\n2000\nF000\n";
        }
        JobData jZero;
        CHECK(JobParser::carregarArquivo(arqZero.string(), jZero));
        CHECK(jZero.temPrioridade && jZero.prioridade == 0);
        CHECK(jZero.temEstimativa && jZero.estimativa == 2);
    }

    std::filesystem::remove_all(tmpDir);

    // Conversores de texto do Scheduler
    CHECK(Scheduler::politicaDeTexto("fcfs") == Politica::FCFS);
    CHECK(Scheduler::politicaDeTexto("sjn") == Politica::SJN);
    CHECK(Scheduler::politicaDeTexto("rr") == Politica::RR);
    CHECK(Scheduler::politicaDeTexto("prio") == Politica::PRIORIDADE);
    CHECK(Scheduler::modoDeTexto("np") == Modo::NAO_PREEMPTIVO);
    CHECK(Scheduler::modoDeTexto("p") == Modo::PREEMPTIVO);

    bool lancouPol = false;
    try { (void)Scheduler::politicaDeTexto("invalida"); }
    catch (const std::exception&) { lancouPol = true; }
    CHECK(lancouPol);

    bool lancouModo = false;
    try { (void)Scheduler::modoDeTexto("invalido"); }
    catch (const std::exception&) { lancouModo = true; }
    CHECK(lancouModo);
}

// ============================================================================
// 2. Regra Estrita de Lote Fechado (t = 0)
// ============================================================================
void testarAdmissaoEstritaT0() {
    std::cout << "[TEST 2] Regra estrita de admissao em lote fechado (t = 0)...\n";

    for (Politica pol : {Politica::FCFS, Politica::SJN, Politica::RR, Politica::PRIORIDADE}) {
        Scheduler sched(pol, Modo::PREEMPTIVO, 10, 50);
        CHECK(sched.vazio());
        CHECK(sched.tamanho() == 0);
        CHECK(sched.proximo(0) == nullptr);

        PCB p1(1, "j1", 3, 20);
        PCB p2(2, "j2", 5, 10);
        sched.admitir(&p1, 0);
        CHECK(!sched.vazio());
        CHECK(sched.tamanho() == 1);
        CHECK(sched.getFila().size() == 1);

        for (uint64_t tickInvalido : {1ULL, 2ULL, 50ULL, 999ULL}) {
            bool lancouLogicError = false;
            try {
                sched.admitir(&p2, tickInvalido);
            } catch (const std::logic_error&) {
                lancouLogicError = true;
            }
            CHECK_MSG(lancouLogicError,
                      "admitir(pcb, " + std::to_string(tickInvalido) + ") deveria lancar logic_error");
        }
        CHECK(sched.tamanho() == 1);
    }

    // Tambem valida que Kernel::admitirProcesso rejeita admissao apos tick > 0
    {
        Kernel kernel(1, 5);
        kernel.configurarEscalonador(Politica::FCFS, Modo::NAO_PREEMPTIVO, 10, 50);
        MMU mmu(PoliticaSubstituicao::FIFO, 16, 0);
        kernel.conectarMMU(&mmu);

        JobData j1 = criarJobLinear(1, 5);
        auto p1 = std::make_unique<PCB>(1, "j1", 0, 5);
        mmu.carregarProcesso(*p1, j1);
        kernel.admitirProcesso(std::move(p1));
        kernel.executarPasso(); // avanca tickGlobal para 1

        auto p2 = std::make_unique<PCB>(2, "j2", 0, 5);
        mmu.carregarProcesso(*p2, j1);
        bool rejeitou = false;
        try {
            kernel.admitirProcesso(std::move(p2));
        } catch (const std::logic_error&) {
            rejeitou = true;
        }
        CHECK_MSG(rejeitou, "Kernel::admitirProcesso em tick > 0 deveria lancar std::logic_error");
    }
}

// ============================================================================
// 3. Ordem FCFS vs SJN & Desempate Deterministico por Menor PID
// ============================================================================
void testarOrdemFCFSeSJNeDesempatePID() {
    std::cout << "[TEST 3] Ordem FCFS vs SJN e desempate deterministico por menor PID...\n";

    // Unitario: desempate por menor PID no SJN mesmo com insercao fora de ordem
    {
        Scheduler sjn(Politica::SJN, Modo::NAO_PREEMPTIVO, 10, 50);
        PCB p4(4, "p4", 0, 50);
        PCB p1(1, "p1", 0, 300);
        PCB p2(2, "p2", 0, 50);
        PCB p3(3, "p3", 0, 150);

        sjn.admitir(&p4, 0);
        sjn.admitir(&p1, 0);
        sjn.admitir(&p2, 0);
        sjn.admitir(&p3, 0);

        PCB* r1 = sjn.proximo(0);
        PCB* r2 = sjn.proximo(0);
        PCB* r3 = sjn.proximo(0);
        PCB* r4 = sjn.proximo(0);
        CHECK(sjn.vazio());
        CHECK(r1 && r1->pid == 2); // est=50, menor PID entre {2, 4}
        CHECK(r2 && r2->pid == 4); // est=50
        CHECK(r3 && r3->pid == 3); // est=150
        CHECK(r4 && r4->pid == 1); // est=300
    }

    // Unitario: desempate por menor PID em PRIORIDADE
    {
        Scheduler prio(Politica::PRIORIDADE, Modo::NAO_PREEMPTIVO, 10, 50);
        PCB p5(5, "p5", 7, 10);
        PCB p2(2, "p2", 7, 10);
        PCB p3(3, "p3", 9, 10);
        PCB p1(1, "p1", 4, 10);

        prio.admitir(&p5, 0);
        prio.admitir(&p2, 0);
        prio.admitir(&p3, 0);
        prio.admitir(&p1, 0);

        CHECK(prio.proximo(0)->pid == 3); // prio 9
        CHECK(prio.proximo(0)->pid == 2); // prio 7, menor PID
        CHECK(prio.proximo(0)->pid == 5); // prio 7
        CHECK(prio.proximo(0)->pid == 1); // prio 4
    }

    // Integrado no Kernel (n=1): FCFS-NP vs SJN-NP com tempos exatos
    const std::vector<SpecSintetico> specs = {
        {1, 100, 1, 100},
        {2,  10, 1,  10},
        {3,  40, 1,  40},
        {4,  10, 1,  10},
    };

    ResultadoExecucao rFcfs = rodarSinteticos(specs, 1, Politica::FCFS, Modo::NAO_PREEMPTIVO);
    ResultadoExecucao rSjn  = rodarSinteticos(specs, 1, Politica::SJN,  Modo::NAO_PREEMPTIVO);

    CHECK(Metricas::verificarConsistencia(rFcfs).empty());
    CHECK(Metricas::verificarConsistencia(rSjn).empty());

    // FCFS: 1 (100), 2 (110), 3 (150), 4 (160) -> TMR = 520 / 4 = 130.0
    CHECK(rFcfs.processos[0].pid == 1 && rFcfs.processos[0].cicloFim == 100);
    CHECK(rFcfs.processos[1].pid == 2 && rFcfs.processos[1].cicloFim == 110);
    CHECK(rFcfs.processos[2].pid == 3 && rFcfs.processos[2].cicloFim == 150);
    CHECK(rFcfs.processos[3].pid == 4 && rFcfs.processos[3].cicloFim == 160);
    CHECK(perto(rFcfs.resumo.tmr, 130.0));

    // SJN: 2 (10), 4 (20), 3 (60), 1 (160) -> TMR = 250 / 4 = 62.5
    CHECK(rSjn.processos[1].pid == 2 && rSjn.processos[1].cicloFim == 10);
    CHECK(rSjn.processos[3].pid == 4 && rSjn.processos[3].cicloFim == 20);
    CHECK(rSjn.processos[2].pid == 3 && rSjn.processos[2].cicloFim == 60);
    CHECK(rSjn.processos[0].pid == 1 && rSjn.processos[0].cicloFim == 160);
    CHECK(perto(rSjn.resumo.tmr, 62.5));
}

// ============================================================================
// 4. Oraculo Teorico SPT (Shortest Processing Time) em n in {1, 2, 4}
// ============================================================================
void testarOraculoSPT() {
    std::cout << "[TEST 4] Oraculo teorico SPT (SJN-NP minimiza TMR em n=1, 2, 4)...\n";

    // Parte A: Lote sintetico com estimativas 100% exatas e penalidadeFalta = 0
    const std::vector<SpecSintetico> specs = {
        {1,  500, 9,  500},
        {2,   20, 2,   20},
        {3,  180, 7,  180},
        {4,   15, 1,   15},
        {5,  320, 8,  320},
        {6,   45, 4,   45},
        {7,   90, 5,   90},
        {8,   15, 3,   15},
        {9,  240, 6,  240},
        {10,  60, 2,   60},
    };

    for (int nCores : {1, 2, 4}) {
        ResultadoExecucao sjn  = rodarSinteticos(specs, nCores, Politica::SJN,        Modo::NAO_PREEMPTIVO);
        ResultadoExecucao fcfs = rodarSinteticos(specs, nCores, Politica::FCFS,       Modo::NAO_PREEMPTIVO);
        ResultadoExecucao rr   = rodarSinteticos(specs, nCores, Politica::RR,         Modo::NAO_PREEMPTIVO);
        ResultadoExecucao prio = rodarSinteticos(specs, nCores, Politica::PRIORIDADE, Modo::NAO_PREEMPTIVO);

        CHECK(sjn.resumo.tmr <= fcfs.resumo.tmr + 1e-9);
        CHECK(sjn.resumo.tmr <= rr.resumo.tmr + 1e-9);
        CHECK(sjn.resumo.tmr <= prio.resumo.tmr + 1e-9);
        CHECK(sjn.resumo.tmr < fcfs.resumo.tmr); // estritamente menor pois PID 1 (500) vem na frente no FCFS
    }

    // Parte B: Lote real tests/lotes/misto/*.txt em n in {1, 2, 4}
    const auto misto = loteMistoArquivos();
    for (uint32_t penFalta : {0U, 50U}) {
        for (int nCores : {1, 2, 4}) {
            ResultadoExecucao sjn  = rodarArquivosReais(misto, nCores, Politica::SJN,        Modo::NAO_PREEMPTIVO, 10, 50, 5, PoliticaSubstituicao::FIFO, 64, penFalta);
            ResultadoExecucao fcfs = rodarArquivosReais(misto, nCores, Politica::FCFS,       Modo::NAO_PREEMPTIVO, 10, 50, 5, PoliticaSubstituicao::FIFO, 64, penFalta);
            ResultadoExecucao rr   = rodarArquivosReais(misto, nCores, Politica::RR,         Modo::NAO_PREEMPTIVO, 10, 50, 5, PoliticaSubstituicao::FIFO, 64, penFalta);
            ResultadoExecucao prio = rodarArquivosReais(misto, nCores, Politica::PRIORIDADE, Modo::NAO_PREEMPTIVO, 10, 50, 5, PoliticaSubstituicao::FIFO, 64, penFalta);

            CHECK(Metricas::verificarConsistencia(sjn).empty());
            CHECK_MSG(sjn.resumo.tmr <= fcfs.resumo.tmr + 1e-9,
                      "SPT violado vs FCFS no misto (n=" + std::to_string(nCores) + ", pen=" + std::to_string(penFalta) + ")");
            CHECK_MSG(sjn.resumo.tmr <= rr.resumo.tmr + 1e-9,
                      "SPT violado vs RR no misto (n=" + std::to_string(nCores) + ", pen=" + std::to_string(penFalta) + ")");
            CHECK_MSG(sjn.resumo.tmr <= prio.resumo.tmr + 1e-9,
                      "SPT violado vs PRIO no misto (n=" + std::to_string(nCores) + ", pen=" + std::to_string(penFalta) + ")");
        }
    }
}

// ============================================================================
// 5. Round Robin (RR) Preemptivo, Custo de Troca, 1 Processo Ativo & cicloInicio
// ============================================================================
void testarRoundRobinECustoTroca() {
    std::cout << "[TEST 5] Round Robin preemptivo, custo de troca, 1 processo ativo e cicloInicio...\n";

    // 3 processos de 25 instrucoes em 1 nucleo, Q = 10, custoTroca = 5 vs 0
    const std::vector<SpecSintetico> tresIguais = {
        {1, 25, 0, 25},
        {2, 25, 0, 25},
        {3, 25, 0, 25},
    };

    ResultadoExecucao rrCusto5 = rodarSinteticos(tresIguais, 1, Politica::RR, Modo::PREEMPTIVO, 10, 50, 5);
    ResultadoExecucao rrCusto0 = rodarSinteticos(tresIguais, 1, Politica::RR, Modo::PREEMPTIVO, 10, 50, 0);

    CHECK(Metricas::verificarConsistencia(rrCusto5).empty());
    CHECK(Metricas::verificarConsistencia(rrCusto0).empty());

    // Alternancia justa: 3 processos de 25 com Q=10 precisam de 3 fatias cada -> >= 6 trocas
    CHECK(rrCusto5.resumo.trocasContexto >= 6);
    CHECK(rrCusto5.resumo.trocasContexto == rrCusto0.resumo.trocasContexto);

    // ciclosTroca == trocasContexto * custoTroca em cada nucleo
    CHECK(rrCusto5.nucleos[0].ciclosTroca ==
          static_cast<uint64_t>(rrCusto5.nucleos[0].trocasContexto) * 5ULL);
    CHECK(rrCusto0.nucleos[0].ciclosTroca == 0ULL);
    CHECK(rrCusto0.resumo.ciclosTroca == 0ULL);
    CHECK(rrCusto0.resumo.trocasContexto > 0ULL);

    // Diferenca exata de makespan entre custo=5 e custo=0 deve ser os ciclos de troca
    CHECK(rrCusto5.resumo.makespan - rrCusto0.resumo.makespan == rrCusto5.resumo.ciclosTroca);

    // Ordem justa de conclusao: PID 1 < PID 2 < PID 3, todos terminando na 3a rodada
    CHECK(rrCusto0.processos[0].cicloFim == 65); // 10+10+10 + 10+10+10 + 5 = 65
    CHECK(rrCusto0.processos[1].cicloFim == 70); // 65 + 5 = 70
    CHECK(rrCusto0.processos[2].cicloFim == 75); // 70 + 5 = 75

    // cicloInicio do PID 1 (despachado em t=0) DEVE permanecer 0 apos multiplas preempcoes!
    CHECK(rrCusto5.processos[0].pid == 1);
    CHECK(rrCusto5.processos[0].cicloInicio == 0);
    CHECK(rrCusto5.processos[1].pid == 2);
    CHECK(rrCusto5.processos[1].cicloInicio > 0);
    CHECK(rrCusto5.processos[2].pid == 3);
    CHECK(rrCusto5.processos[2].cicloInicio > rrCusto5.processos[1].cicloInicio);

    // Caso de borda CRITICO: apenas 1 processo ativo estourando varios quantuns -> ZERO trocas!
    {
        const std::vector<SpecSintetico> umSo = {{1, 45, 0, 45}};
        ResultadoExecucao r1 = rodarSinteticos(umSo, 1, Politica::RR, Modo::PREEMPTIVO, 10, 50, 5);
        CHECK(Metricas::verificarConsistencia(r1).empty());
        CHECK(r1.resumo.trocasContexto == 0);
        CHECK(r1.resumo.ciclosTroca == 0);
        CHECK(r1.resumo.makespan == 45);
        CHECK(r1.processos[0].cicloInicio == 0);
    }

    // Quando sobra apenas 1 processo vivo no final, os quantuns finais nao geram trocas espurias
    {
        const std::vector<SpecSintetico> curtoELongo = {
            {1, 10, 0, 10}, // termina no fim do 1o quantum
            {2, 55, 0, 55}, // fica sozinho pelos 5 quantuns restantes!
        };
        ResultadoExecucao rCL = rodarSinteticos(curtoELongo, 1, Politica::RR, Modo::PREEMPTIVO, 10, 50, 5);
        CHECK(Metricas::verificarConsistencia(rCL).empty());
        // No maximo 1 troca (de PID 1 para PID 2 se cobrada na transicao), NUNCA 5 trocas de PID 2 consigo mesmo!
        CHECK(rCL.resumo.trocasContexto <= 1);
        CHECK(rCL.nucleos[0].ciclosTroca == static_cast<uint64_t>(rCL.nucleos[0].trocasContexto) * 5ULL);
    }

    // Quantum mede execucao efetiva (stall de falta de pagina NAO consome quantum)
    {
        const std::vector<SpecSintetico> doisComFalta = {
            {1, 10, 0, 10},
            {2, 10, 0, 10},
        };
        // Com Q=10 e penalidadeFalta=50, PID 1 sofre stall de 50 no 1o fetch mas ainda executa
        // todas as 10 instrucoes na sua 1a fatia antes de terminar, sem ser preemptado no meio!
        ResultadoExecucao rStall = rodarSinteticos(doisComFalta, 1, Politica::RR, Modo::PREEMPTIVO, 10, 50, 5, 16, 50);
        CHECK(Metricas::verificarConsistencia(rStall).empty());
        CHECK(rStall.processos[0].cicloFim == 60); // 50 stall + 10 exec = 60 (nao foi preemptado antes de terminar!)
    }
}

// ============================================================================
// 6. Prioridade + Aging Anti-Starvation & RR entre Mesma Prioridade
// ============================================================================
void testarPrioridadeEAging() {
    std::cout << "[TEST 6] Prioridade (maior = mais alta), RR na mesma prioridade e Aging...\n";

    // 6.1 Maior numero = maior prioridade (modo NP)
    {
        const std::vector<SpecSintetico> specs = {
            {1, 10, 2, 10},
            {2, 10, 9, 10},
            {3, 10, 5, 10},
            {4, 10, 9, 10}, // empata com PID 2 -> PID 2 sai antes por menor PID
        };
        ResultadoExecucao r = rodarSinteticos(specs, 1, Politica::PRIORIDADE, Modo::NAO_PREEMPTIVO);
        CHECK(Metricas::verificarConsistencia(r).empty());
        CHECK(r.processos[1].pid == 2 && r.processos[1].cicloFim == 10);
        CHECK(r.processos[3].pid == 4 && r.processos[3].cicloFim == 20);
        CHECK(r.processos[2].pid == 3 && r.processos[2].cicloFim == 30);
        CHECK(r.processos[0].pid == 1 && r.processos[0].cicloFim == 40);
    }

    // 6.2 Mesma prioridade alterna em Round-Robin no modo PREEMPTIVO
    {
        const std::vector<SpecSintetico> mesmaPrio = {
            {1, 25, 5, 25},
            {2, 25, 5, 25},
            {3, 25, 5, 25},
        };
        ResultadoExecucao r = rodarSinteticos(mesmaPrio, 1, Politica::PRIORIDADE, Modo::PREEMPTIVO,
                                              10, 100000, 0);
        CHECK(Metricas::verificarConsistencia(r).empty());
        CHECK(r.resumo.trocasContexto >= 6);
        CHECK(r.processos[0].cicloFim == 65);
        CHECK(r.processos[1].cicloFim == 70);
        CHECK(r.processos[2].cicloFim == 75);
    }

    // 6.3 Teste unitario do mecanismo de aging + reset de prioridadeEfetiva no despacho
    {
        Scheduler sched(Politica::PRIORIDADE, Modo::PREEMPTIVO, 10, 20);
        PCB pBaixo(1, "baixo", 1, 15);
        PCB pAlto(2, "alto", 4, 200);

        sched.admitir(&pBaixo, 0);
        sched.admitir(&pAlto, 0);

        PCB* escolhido = sched.proximo(0);
        CHECK(escolhido == &pAlto);
        CHECK(pBaixo.prioridadeEfetiva == 1);

        // Simula passagem dos ticks 1..100 na fila (intervaloAging = 20 -> +5 de aging)
        for (uint64_t t = 1; t <= 100; ++t) {
            pBaixo.ciclosEspera++;
            sched.envelhecer(t);
        }
        CHECK(pBaixo.prioridadeEfetiva >= 5); // superou prioridade 4 de pAlto!

        pAlto.quantumUsado = 10;
        CHECK(sched.devePreemptar(pAlto));
        sched.devolver(&pAlto, 100);

        PCB* despachado = sched.proximo(100);
        CHECK(despachado == &pBaixo);
        // Ao ser despachado, prioridadeEfetiva DEVE voltar para prioridadeBase!
        CHECK(pBaixo.prioridadeEfetiva == pBaixo.prioridadeBase);
        CHECK(pBaixo.prioridadeEfetiva == 1);
    }

    // 6.4 Teste integrado no Kernel: Sem aging (starvation) vs Com aging (anti-starvation)
    {
        const std::vector<SpecSintetico> cenarioStarvation = {
            {1,  15, 1,  15}, // curto, baixa prioridade (1)
            {2, 200, 5, 200}, // longo, alta prioridade (5)
            {3, 200, 5, 200}, // longo, alta prioridade (5)
            {4, 200, 5, 200}, // longo, alta prioridade (5)
        };

        // Sem aging (intervaloAging = 0)
        ResultadoExecucao semAging = rodarSinteticos(
            cenarioStarvation, 1, Politica::PRIORIDADE, Modo::PREEMPTIVO, 10, 0, 0);
        CHECK(Metricas::verificarConsistencia(semAging).empty());
        // Sem aging, PID 1 so roda depois que PID 2, 3 e 4 terminam (600 + 15 = 615 ciclos)!
        CHECK(semAging.processos[0].cicloFim == 615);
        CHECK(semAging.processos[0].cicloFim > semAging.processos[1].cicloFim);
        CHECK(semAging.processos[0].cicloFim > semAging.processos[2].cicloFim);
        CHECK(semAging.processos[0].cicloFim > semAging.processos[3].cicloFim);

        // Com aging (intervaloAging = 20)
        std::vector<int> priosFinais;
        ResultadoExecucao comAging = rodarSinteticos(
            cenarioStarvation, 1, Politica::PRIORIDADE, Modo::PREEMPTIVO, 10, 20, 0, 64, 0, &priosFinais);
        CHECK(Metricas::verificarConsistencia(comAging).empty());

        // Com aging=20, PID 1 ganha seu 1o quantum em t=100..110 (resetando prioEfetiva para 1)
        // e seu 2o quantum em t=210..215 (cicloFim exato = 215 << 615 dos processos longos)!
        CHECK(comAging.processos[0].cicloFim == 215);
        CHECK(comAging.processos[0].cicloFim < comAging.processos[1].cicloFim);
        CHECK(comAging.processos[0].cicloFim < comAging.processos[2].cicloFim);
        CHECK(comAging.processos[0].cicloFim < comAging.processos[3].cicloFim);
        CHECK(!priosFinais.empty() && priosFinais[0] == 1); // prioridadeEfetiva voltou para base (1)

        // Com aging (intervaloAging = 50) em processos longos de 300 instrucoes
        const std::vector<SpecSintetico> cenarioStarvation50 = {
            {1,  15, 1,  15},
            {2, 300, 4, 300},
            {3, 300, 4, 300},
            {4, 300, 4, 300},
        };
        ResultadoExecucao comAging50 = rodarSinteticos(
            cenarioStarvation50, 1, Politica::PRIORIDADE, Modo::PREEMPTIVO, 10, 50, 0, 64, 0, &priosFinais);
        CHECK(Metricas::verificarConsistencia(comAging50).empty());
        CHECK(comAging50.processos[0].cicloFim < comAging50.processos[1].cicloFim);
        CHECK(comAging50.processos[0].cicloFim < comAging50.processos[2].cicloFim);
        CHECK(comAging50.processos[0].cicloFim < comAging50.processos[3].cicloFim);
        CHECK(!priosFinais.empty() && priosFinais[0] == 1);
    }
}

// ============================================================================
// 7. Equivalencias Formais Exatas + SRTF (Unitario e Integrado)
// ============================================================================
void verificarEquivalenciaExata(const ResultadoExecucao& a, const ResultadoExecucao& b,
                                const std::string& rotulo) {
    CHECK_MSG(a.resumo.makespan == b.resumo.makespan, rotulo + " makespan");
    CHECK_MSG(perto(a.resumo.tme, b.resumo.tme), rotulo + " tme");
    CHECK_MSG(perto(a.resumo.tmr, b.resumo.tmr), rotulo + " tmr");
    CHECK_MSG(a.resumo.trocasContexto == b.resumo.trocasContexto, rotulo + " trocasContexto");
    CHECK_MSG(a.resumo.ciclosTroca == b.resumo.ciclosTroca, rotulo + " ciclosTroca");
    CHECK_MSG(a.resumo.faltasPagina == b.resumo.faltasPagina, rotulo + " faltasPagina");
    CHECK_MSG(a.processos.size() == b.processos.size(), rotulo + " num processos");

    for (size_t i = 0; i < std::min(a.processos.size(), b.processos.size()); ++i) {
        CHECK_MSG(a.processos[i].pid == b.processos[i].pid, rotulo + " pid");
        CHECK_MSG(a.processos[i].cicloInicio == b.processos[i].cicloInicio, rotulo + " cicloInicio");
        CHECK_MSG(a.processos[i].cicloFim == b.processos[i].cicloFim, rotulo + " cicloFim");
        CHECK_MSG(a.processos[i].tempoEspera == b.processos[i].tempoEspera, rotulo + " tempoEspera");
        CHECK_MSG(a.processos[i].ciclosExecucao == b.processos[i].ciclosExecucao, rotulo + " ciclosExecucao");
        CHECK_MSG(a.processos[i].ciclosStall == b.processos[i].ciclosStall, rotulo + " ciclosStall");
        CHECK_MSG(a.processos[i].trocasContexto == b.processos[i].trocasContexto, rotulo + " proc trocasContexto");
    }
}

void testarEquivalenciasESRTF() {
    std::cout << "[TEST 7] Equivalencias formais (FCFS-P == RR-P, RR-NP == FCFS-NP) e SRTF...\n";

    const auto misto = loteMistoArquivos();

    for (int nCores : {1, 2, 4}) {
        // 7.1 FCFS + PREEMPTIVO === RR + PREEMPTIVO
        ResultadoExecucao fcfsP = rodarArquivosReais(
            misto, nCores, Politica::FCFS, Modo::PREEMPTIVO, 10, 50, 5, PoliticaSubstituicao::FIFO, 8, 50);
        ResultadoExecucao rrP = rodarArquivosReais(
            misto, nCores, Politica::RR, Modo::PREEMPTIVO, 10, 50, 5, PoliticaSubstituicao::FIFO, 8, 50);
        verificarEquivalenciaExata(fcfsP, rrP, "FCFS-P == RR-P (n=" + std::to_string(nCores) + ")");

        // 7.2 RR + NAO_PREEMPTIVO === FCFS + NAO_PREEMPTIVO
        ResultadoExecucao rrNP = rodarArquivosReais(
            misto, nCores, Politica::RR, Modo::NAO_PREEMPTIVO, 10, 50, 5, PoliticaSubstituicao::FIFO, 8, 50);
        ResultadoExecucao fcfsNP = rodarArquivosReais(
            misto, nCores, Politica::FCFS, Modo::NAO_PREEMPTIVO, 10, 50, 5, PoliticaSubstituicao::FIFO, 8, 50);
        verificarEquivalenciaExata(rrNP, fcfsNP, "RR-NP == FCFS-NP (n=" + std::to_string(nCores) + ")");

        // 7.3 SJN + PREEMPTIVO (SRTF) em lote fechado com estimativas exatas coincide com SJN + NAO_PREEMPTIVO
        ResultadoExecucao sjnP = rodarArquivosReais(
            misto, nCores, Politica::SJN, Modo::PREEMPTIVO, 10, 50, 5, PoliticaSubstituicao::FIFO, 64, 0);
        ResultadoExecucao sjnNP = rodarArquivosReais(
            misto, nCores, Politica::SJN, Modo::NAO_PREEMPTIVO, 10, 50, 5, PoliticaSubstituicao::FIFO, 64, 0);
        CHECK(sjnP.resumo.trocasContexto == 0);
        verificarEquivalenciaExata(sjnP, sjnNP, "SJN-P == SJN-NP lote fechado (n=" + std::to_string(nCores) + ")");
    }

    // 7.4 Teste unitario SRTF: processo rodando com tempo restante MAIOR que processo na fila ao fim do quantum
    {
        Scheduler srtf(Politica::SJN, Modo::PREEMPTIVO, 10, 50);
        PCB pCurtoNaFila(2, "curto", 0, 30);     // restante = 30
        PCB pLongoRodando(1, "longo", 0, 100);   // vai rodar 10 -> restante = 90

        srtf.admitir(&pCurtoNaFila, 0);
        pLongoRodando.estado = EstadoProcesso::EXECUTANDO;
        pLongoRodando.instrucoesExecutadas = 10; // restante = 90 > 30
        pLongoRodando.quantumUsado = 10;

        CHECK(srtf.devePreemptar(pLongoRodando));
        srtf.devolver(&pLongoRodando, 10);

        PCB* escolhido = srtf.proximo(10);
        CHECK(escolhido == &pCurtoNaFila); // SRTF preemptou e escolheu o menor restante (30 < 90)!

        PCB* segundo = srtf.proximo(10);
        CHECK(segundo == &pLongoRodando);
    }

    // Caso complementar SRTF: quando processo rodando continua tendo menor restante que todos da fila
    {
        Scheduler srtf(Politica::SJN, Modo::PREEMPTIVO, 10, 50);
        PCB pMaiorNaFila(2, "maior", 0, 80);   // restante = 80
        PCB pMenorRodando(1, "menor", 0, 50);  // rodou 10 -> restante = 40 < 80

        srtf.admitir(&pMaiorNaFila, 0);
        pMenorRodando.estado = EstadoProcesso::EXECUTANDO;
        pMenorRodando.instrucoesExecutadas = 10;
        pMenorRodando.quantumUsado = 10;

        if (srtf.devePreemptar(pMenorRodando)) {
            srtf.devolver(&pMenorRodando, 10);
            PCB* reescolhido = srtf.proximo(10);
            CHECK(reescolhido == &pMenorRodando); // continua sendo o menor restante!
        } else {
            CHECK(!srtf.devePreemptar(pMenorRodando));
        }
    }
}

// ============================================================================
// 8. Invariantes Globais de Metricas::verificarConsistencia (8 combinacoes x n={1,2,4})
//    + Integridade de Contexto e Memoria sob Faltas de Pagina + Preempcao
// ============================================================================
void testarInvariantesTodasCombinacoes() {
    std::cout << "[TEST 8] Invariantes globais (4 politicas x 2 modos x n={1,2,4}) com Page Faults...\n";

    // Seleciona um conjunto misto com lacos, memoria espalhada e prioridades diversas
    const std::vector<std::string> jobs = {
        "tests/lotes/misto/misto_01_curto_a.txt",
        "tests/lotes/misto/misto_03_mem_ciclo.txt",
        "tests/lotes/misto/misto_04_curto_b.txt",
        "tests/lotes/misto/misto_05_cpu_medio.txt",
        "tests/lotes/misto/misto_07_cpu_curto.txt",
        "tests/lotes/misto/misto_08_mem_varredura.txt",
    };

    // Referencia funcional isolada (1 core, FCFS-NP, memoria folgada)
    std::map<int, SnapshotFinal> gabarito;
    ResultadoExecucao ref = rodarArquivosReais(
        jobs, 1, Politica::FCFS, Modo::NAO_PREEMPTIVO, 10, 50, 0,
        PoliticaSubstituicao::LRU, 64, 50, &gabarito);
    CHECK(Metricas::verificarConsistencia(ref).empty());
    CHECK(ref.resumo.concluidos == jobs.size());

    const Politica politicas[] = {Politica::FCFS, Politica::SJN, Politica::RR, Politica::PRIORIDADE};
    const Modo modos[] = {Modo::NAO_PREEMPTIVO, Modo::PREEMPTIVO};

    for (int nCores : {1, 2, 4}) {
        for (Politica pol : politicas) {
            for (Modo modo : modos) {
                // Molduras = 4 forca substituicoes intensas e write-backs no meio de preempcoes!
                PoliticaSubstituicao subst =
                    (nCores == 2) ? PoliticaSubstituicao::LRU : PoliticaSubstituicao::FIFO;
                std::map<int, SnapshotFinal> snaps;
                ResultadoExecucao r = rodarArquivosReais(
                    jobs, nCores, pol, modo,
                    /*quantum=*/7, /*aging=*/20, /*custoTroca=*/5,
                    subst, /*molduras=*/4, /*penalidadeFalta=*/50, &snaps);

                const std::string tag = "cfg(" + std::string(strPolitica(pol)) + "-" +
                                        strModo(modo) + ", n=" + std::to_string(nCores) + ")";

                auto erros = Metricas::verificarConsistencia(r);
                if (!erros.empty()) {
                    for (const auto& e : erros) {
                        std::cerr << "  [INVARIANTE " << tag << "] " << e << "\n";
                    }
                }
                CHECK_MSG(erros.empty(), "verificarConsistencia falhou em " + tag);
                CHECK_MSG(r.resumo.concluidos == jobs.size() && r.resumo.abortados == 0,
                          "Nem todos finalizaram em " + tag);
                CHECK_MSG(r.resumo.faltasPagina > 0, "Deveria haver faltas de pagina em " + tag);

                // Checa ciclosTroca == trocasContexto * custoTroca em cada nucleo
                for (const auto& k : r.nucleos) {
                    CHECK_MSG(k.ciclosTroca == static_cast<uint64_t>(k.trocasContexto) * 5ULL,
                              "ciclosTroca != trocasContexto * 5 em " + tag);
                }

                // Checa ausencia de sobreposicao nos segmentos da timeline por nucleo
                for (size_t i = 0; i < r.timeline.size(); ++i) {
                    for (size_t j = i + 1; j < r.timeline.size(); ++j) {
                        if (r.timeline[i].nucleo == r.timeline[j].nucleo) {
                            bool disjuntos = (r.timeline[i].fim <= r.timeline[j].inicio) ||
                                             (r.timeline[j].fim <= r.timeline[i].inicio);
                            CHECK_MSG(disjuntos, "Sobreposicao na timeline em " + tag);
                        }
                    }
                }

                // Checa integridade de registradores, contagem de instrucoes e RAM final de cada PID
                for (const auto& [pid, esp] : gabarito) {
                    CHECK_MSG(snaps.count(pid) == 1, "PID ausente em " + tag);
                    if (snaps.count(pid)) {
                        CHECK_MSG(snaps[pid].instrucoes == esp.instrucoes,
                                  "Instrucoes divergem do gabarito em " + tag + " PID " + std::to_string(pid));
                        CHECK_MSG(snaps[pid].regs == esp.regs,
                                  "Registradores corrompidos em " + tag + " PID " + std::to_string(pid));
                        CHECK_MSG(snaps[pid].dados == esp.dados,
                                  "Memoria logica corrompida em " + tag + " PID " + std::to_string(pid));
                    }
                }
            }
        }
    }

    // Protecao do lote sob preempcao: job com opcode invalido/loop infinito aborta sem derrubar os demais
    {
        MMU mmu(PoliticaSubstituicao::FIFO, 16, 50);
        Kernel kernel(2, 5, /*limiteInst=*/30);
        kernel.conectarMMU(&mmu);
        kernel.configurarEscalonador(Politica::RR, Modo::PREEMPTIVO, 5, 20);

        JobData jBom = criarJobLinear(1, 20);
        JobData jOpcodeInv;
        jOpcodeInv.id = 2;
        jOpcodeInv.instrucoes = {0x2000, 0x2000, 0xE000, 0xF000}; // 0xE = opcode invalido
        JobData jLoopInf;
        jLoopInf.id = 3;
        jLoopInf.instrucoes = {0x8000}; // JUMP 0x000 infinito -> estoura limiteInst=30
        JobData jBom2 = criarJobLinear(4, 18);

        JobData lista[] = {jBom, jOpcodeInv, jLoopInf, jBom2};
        for (int idx = 0; idx < 4; ++idx) {
            auto p = std::make_unique<PCB>(idx + 1, "prot_" + std::to_string(idx + 1), 0, 20);
            p->contexto.PC = 0x000;
            mmu.carregarProcesso(*p, lista[idx]);
            kernel.admitirProcesso(std::move(p));
        }

        kernel.rodarSimulacao();
        ConfigExperimento ce;
        ce.politica = "rr";
        ce.modo = "p";
        ce.nucleos = 2;
        ce.quantum = 5;
        ce.custoTroca = 5;
        ResultadoExecucao rProt = coletarResultado(kernel, mmu, ce);

        CHECK(Metricas::verificarConsistencia(rProt).empty());
        CHECK(rProt.resumo.concluidos == 2);
        CHECK(rProt.resumo.abortados == 2);
        CHECK(mmu.moldurasLivres() == 16);
    }
}

} // namespace

int main() {
    std::cout << "==================================================================\n";
    std::cout << "  SUITE DE TESTES FORMAIS: ESCALONADOR, PARSER E KERNEL MULTICORE \n";
    std::cout << "==================================================================\n";

    testarParserDiretivas();
    testarAdmissaoEstritaT0();
    testarOrdemFCFSeSJNeDesempatePID();
    testarOraculoSPT();
    testarRoundRobinECustoTroca();
    testarPrioridadeEAging();
    testarEquivalenciasESRTF();
    testarInvariantesTodasCombinacoes();

    std::cout << "------------------------------------------------------------------\n";
    std::cout << "Total de verificacoes executadas: " << g_checagens << "\n";
    if (g_falhas > 0) {
        std::cerr << "[FALHA] " << g_falhas << " verificacao(oes) falharam em test_scheduler!\n";
        return EXIT_FAILURE;
    }
    std::cout << "[SUCESSO] TODOS OS TESTES DE ESCALONAMENTO PASSARAM 100%!\n";
    return EXIT_SUCCESS;
}
