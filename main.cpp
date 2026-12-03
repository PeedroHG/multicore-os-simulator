#include "src/config.hpp"
#include "src/kernel.hpp"
#include "src/pcb.hpp"
#include "src/mmu.hpp"
#include "src/scheduler.hpp"
#include "loader/parser.hpp"
#include "loader/coletor.hpp"
#include "loader/reporter.hpp"
#include "src/memory.hpp"
#include "src/defines.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>

static const char* nomeEstado(EstadoProcesso e) {
    switch (e) {
        case EstadoProcesso::NOVO:       return "NOVO";
        case EstadoProcesso::PRONTO:     return "PRONTO";
        case EstadoProcesso::EXECUTANDO: return "EXECUTANDO";
        case EstadoProcesso::FINALIZADO: return "FINALIZADO";
        case EstadoProcesso::ABORTADO:   return "ABORTADO";
    }
    return "?";
}

static std::string escaparCSV(const std::string& s) {
    if (s.find_first_of(",\"\n\r") == std::string::npos) {
        return s;
    }
    std::string out = "\"";
    for (char c : s) {
        if (c == '"') out += "\"\"";
        else out += c;
    }
    out += "\"";
    return out;
}

static int executarModoPerfil(const ConfiguracaoSimulador& cfg) {
    struct LinhaPerfil {
        std::string arquivo;
        std::size_t estaticas;
        uint32_t executadas;
        std::string estado;
        std::string diretiva;
    };

    std::vector<LinhaPerfil> resultados;
    for (const std::string& caminho : cfg.arquivosJobs) {
        JobData job;
        if (!JobParser::carregarArquivo(caminho, job)) {
            std::cerr << "[AVISO] Falha ao ler arquivo de job no perfilamento: " << caminho << "\n";
            continue;
        }

        MMU mmu(PoliticaSubstituicao::FIFO, 4064, 0);
        mmu.setRegistrarRastro(false);
        Kernel k(1, 0);
        k.conectarMMU(&mmu);

        auto pcb = std::make_unique<PCB>(1, caminho);
        pcb->contexto.PC = 0x000;
        PCB* ref = pcb.get();

        try {
            mmu.carregarProcesso(*pcb, job);
            k.admitirProcesso(std::move(pcb));
            k.rodarSimulacao();
        } catch (const std::exception& e) {
            std::cerr << "[AVISO] Erro ao perfilar " << caminho << ": " << e.what() << "\n";
            continue;
        }

        const uint32_t estSugerida = std::max<uint32_t>(1U, ref->instrucoesExecutadas);
        resultados.push_back({
            caminho,
            job.instrucoes.size(),
            ref->instrucoesExecutadas,
            nomeEstado(ref->estado),
            ".estimate " + std::to_string(estSugerida)
        });
    }

    if (resultados.empty()) {
        std::cerr << "[ERRO] Nenhum job valido pode ser perfilado.\n";
        return 1;
    }

    std::size_t colArq = 38;
    for (const auto& r : resultados) {
        if (r.arquivo.size() + 2 > colArq) {
            colArq = r.arquivo.size() + 2;
        }
    }

    std::ostringstream logStream;
    logStream << "==================================================================================\n";
    logStream << "  SIMULADOR RISC MULTICORE - MODO DE PERFILAMENTO (--perfil)\n";
    logStream << "==================================================================================\n";
    logStream << std::left
              << std::setw(static_cast<int>(colArq)) << "Arquivo"
              << std::setw(12) << "Estaticas"
              << std::setw(13) << "Executadas"
              << std::setw(13) << "Estado"
              << "Diretiva Sugerida\n";
    logStream << "----------------------------------------------------------------------------------\n";
    for (const auto& r : resultados) {
        logStream << std::left
                  << std::setw(static_cast<int>(colArq)) << r.arquivo
                  << std::setw(12) << r.estaticas
                  << std::setw(13) << r.executadas
                  << std::setw(13) << r.estado
                  << r.diretiva << "\n";
    }
    logStream << "==================================================================================\n";

    std::cout << logStream.str();

    std::error_code ec;
    std::filesystem::create_directories(cfg.dirSaida, ec);
    const std::string caminhoCsv = cfg.dirSaida + "/perfil.csv";
    const std::string caminhoLog = cfg.dirSaida + "/perfil.log";

    std::ofstream csvOut(caminhoCsv, std::ios::trunc);
    if (csvOut) {
        csvOut << "arquivo,instrucoes_estaticas,instrucoes_executadas,estado,diretiva_sugerida\n";
        for (const auto& r : resultados) {
            csvOut << escaparCSV(r.arquivo) << ','
                   << r.estaticas << ','
                   << r.executadas << ','
                   << r.estado << ','
                   << r.diretiva << '\n';
        }
    } else {
        std::cerr << "[AVISO] Nao foi possivel salvar " << caminhoCsv << "\n";
    }

    std::ofstream logOut(caminhoLog, std::ios::trunc);
    if (logOut) {
        logOut << logStream.str();
    } else {
        std::cerr << "[AVISO] Nao foi possivel salvar " << caminhoLog << "\n";
    }

    std::cout << "[PERFIL] Relatorios salvos em " << caminhoCsv << " e " << caminhoLog << "\n";
    return 0;
}

int main(int argc, char* argv[]) {
    // 1. Faz o parse dos argumentos do terminal
    ConfiguracaoSimulador cfg = ConfiguracaoSimulador::parse(argc, argv);
    if (cfg.modoPerfil) {
        return executarModoPerfil(cfg);
    }

    cfg.imprimir();

    // 2. Valida politica/modo de escalonamento e inicializa a MMU real (Pessoa 2)
    Politica polEsc;
    Modo modoEsc;
    std::unique_ptr<MMU> mmu;
    try {
        polEsc = Scheduler::politicaDeTexto(cfg.politica);
        modoEsc = Scheduler::modoDeTexto(cfg.modo);
        mmu = std::make_unique<MMU>(MMU::politicaDeTexto(cfg.substituicao),
                                    cfg.numMolduras, cfg.penalidadeFalta);
    } catch (const std::exception& e) {
        std::cerr << "[ERRO] " << e.what() << "\n";
        return 1;
    }

    // 3. Inicializa o Kernel com o numero de nucleos configurado, escalonador e MMU
    Kernel kernel(cfg.numCores, cfg.custoTroca);
    try {
        kernel.configurarEscalonador(polEsc, modoEsc, cfg.quantum, cfg.intervaloAging);
    } catch (const std::exception& e) {
        std::cerr << "[ERRO] " << e.what() << "\n";
        return 1;
    }
    kernel.conectarMMU(mmu.get());

    // 4. Carga do Lote fechado no tick t=0 (regra estrita do PDF): a imagem de
    //    cada job vai para o Disco Virtual; as paginas entram sob demanda.
    std::cout << "[KERNEL] Carregando lote inicial de processos no tick t=0...\n";
    for (size_t i = 0; i < cfg.arquivosJobs.size(); ++i) {
        const std::string& caminho = cfg.arquivosJobs[i];
        int pid = static_cast<int>(i) + 1;

        JobData job;
        if (!JobParser::carregarArquivo(caminho, job)) {
            std::cerr << "[AVISO] Falha ao ler arquivo de job: " << caminho << "\n";
            continue;
        }

        const int prio = job.temPrioridade ? job.prioridade : 0;
        const uint32_t est = (job.temEstimativa && job.estimativa > 0)
                                 ? job.estimativa
                                 : static_cast<uint32_t>(job.instrucoes.size());
        if (polEsc == Politica::SJN && !job.temEstimativa) {
            std::cerr << "[AVISO] Job sem diretiva .estimate (" << caminho
                      << "); usando instrucoes estaticas (" << est << ") como estimativa.\n";
        }

        auto pcb = std::make_unique<PCB>(pid, caminho, prio, est);
        pcb->prioridadeBase = prio;
        pcb->prioridadeEfetiva = prio;
        pcb->estimativa = est;
        pcb->contexto.PC = 0x000; // PC logico: todo processo comeca em 0
        try {
            mmu->carregarProcesso(*pcb, job);
        } catch (const std::exception& e) {
            std::cerr << "[AVISO] " << e.what() << "\n";
            continue;
        }

        std::cout << "  -> Processo " << pcb->pid << " admitido (" << pcb->nomeArquivo
                  << ", prio=" << pcb->prioridadeBase << ", est=" << pcb->estimativa << ")\n";
        kernel.admitirProcesso(std::move(pcb));
    }

    // 5. Executa a simulacao multicore em lockstep
    std::cout << "\n[KERNEL] Iniciando execucao em lockstep nos nucleos...\n";
    kernel.rodarSimulacao();

    std::cout << "\n===================================================\n";
    std::cout << "[SIMULADOR] Lote concluido com sucesso!\n";
    std::cout << "Tempo total de simulacao (Makespan): " << kernel.getTickGlobal() << " ciclos\n";
    std::cout << "===================================================\n";

    // 6. Resumo do gerenciamento de memoria
    const EstatisticasMemoria& eg = mmu->getEstatisticas();
    std::cout << "\n[MEMORIA] Substituicao " << MMU::nomePolitica(mmu->getPolitica())
              << " | " << mmu->getNumMolduras() << " molduras de usuario\n";
    std::cout << std::left << std::setw(5) << "PID" << std::setw(12) << "Estado"
              << std::setw(9) << "Acessos" << std::setw(8) << "Faltas"
              << std::setw(11) << "WriteBack" << "TaxaFaltas\n";
    for (const auto& p : kernel.getProcessos()) {
        EstatisticasMemoria e = mmu->getEstatisticas(p->pid);
        std::cout << std::left << std::setw(5) << p->pid << std::setw(12) << nomeEstado(p->estado)
                  << std::setw(9) << e.acessos << std::setw(8) << e.faltas
                  << std::setw(11) << e.writebacks << std::fixed << std::setprecision(4)
                  << e.taxaFaltas() << "\n";
    }
    std::cout << "Global: " << eg.acessos << " acessos, " << eg.acertos << " acertos, "
              << eg.faltas << " faltas, " << eg.writebacks << " write-backs (taxa "
              << std::fixed << std::setprecision(4) << eg.taxaFaltas() << ")\n";

    // 7. Exporta o rastro de referencias (OPT de Belady offline) e as metricas
    std::error_code ec;
    std::filesystem::create_directories(cfg.dirSaida, ec);
    const std::string rastro = cfg.dirSaida + "/referencias_memoria.csv";
    const std::string memCsv = cfg.dirSaida + "/memoria.csv";
    if (mmu->exportarRastroCSV(rastro) && mmu->exportarEstatisticasCSV(memCsv)) {
        std::cout << "[MEMORIA] Rastro salvo em " << rastro << " | metricas em " << memCsv << "\n";
    } else {
        std::cerr << "[AVISO] Nao foi possivel gravar os CSVs de memoria em " << cfg.dirSaida << "\n";
    }

    // 8. Metricas formais (Secao 2.4): processos.csv, nucleos.csv, resumo.csv e execucao.log
    ConfigExperimento ce;
    ce.politica = cfg.politica;
    ce.modo = cfg.modo;
    ce.substituicao = cfg.substituicao;
    ce.nucleos = static_cast<uint32_t>(cfg.numCores);
    ce.quantum = (modoEsc == Modo::PREEMPTIVO) ? std::max<uint32_t>(1U, cfg.quantum) : 0;
    ce.molduras = cfg.numMolduras;
    ce.penalidadeFalta = cfg.penalidadeFalta;
    ce.custoTroca = cfg.custoTroca;
    ce.aging = cfg.intervaloAging;

    const ResultadoExecucao resultado = coletarResultado(kernel, *mmu, ce);
    std::cout << "\n";
    Reporter::exibirResumo(resultado);
    if (Reporter::exportar(cfg.dirSaida, resultado)) {
        std::cout << "[METRICAS] processos.csv, nucleos.csv, resumo.csv e execucao.log salvos em "
                  << cfg.dirSaida << "\n";
    } else {
        std::cerr << "[AVISO] Falha ao exportar as metricas em " << cfg.dirSaida << "\n";
    }

    return 0;
}
