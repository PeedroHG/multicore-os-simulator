#include "kernel.hpp"
#include <iostream>
#include <algorithm>
#include <stdexcept>

Kernel::Kernel(int nCores, uint32_t custoTroca, uint32_t limiteInst)
    : numCores(std::max(1, nCores)),
      tickGlobal(0),
      custoTrocaContexto(custoTroca),
      limiteInstrucoesPorJob(limiteInst),
      scheduler(Politica::FCFS, Modo::NAO_PREEMPTIVO, 10, 50) {
    cores.reserve(numCores);
    for (int i = 0; i < numCores; ++i) {
        cores.emplace_back(i);
    }
    contadoresNucleo.assign(numCores, ContadoresNucleo{});
    ultimoPidNucleo.assign(numCores, -1);
    ciclosTrocaRestantes.assign(numCores, 0);
    houvePreempcaoNucleo.assign(numCores, false);
    segmentoAberto.assign(numCores, -1);
}

void Kernel::configurarEscalonador(Politica pol,
                                   Modo modo,
                                   uint32_t quantum,
                                   uint32_t intervaloAging) {
    std::vector<PCB*> jaNaFila = scheduler.getFila();
    scheduler = Scheduler(pol, modo, quantum, intervaloAging);
    if (tickGlobal == 0) {
        for (PCB* p : jaNaFila) {
            scheduler.admitir(p, 0);
        }
    }
}

void Kernel::admitirProcesso(std::unique_ptr<PCB> pcb) {
    if (!pcb) {
        throw std::invalid_argument("Kernel::admitirProcesso: PCB nulo");
    }
    pcb->cicloChegada = tickGlobal;
    scheduler.admitir(pcb.get(), tickGlobal);
    todosProcessos.push_back(std::move(pcb));
}

void Kernel::conectarMMU(InterfaceMMU* m) {
    mmu = m;
    for (auto& core : cores) {
        core.conectarMMU(m);
    }
}

void Kernel::fecharSegmento(int nucleo, uint64_t tick) {
    if (segmentoAberto[nucleo] >= 0) {
        segmentos[segmentoAberto[nucleo]].fim = tick;
        segmentoAberto[nucleo] = -1;
    }
}

void Kernel::encerrarProcesso(CPU& core, PCB* pcb, EstadoProcesso estadoFinal, uint64_t cicloFim) {
    const int idx = static_cast<int>(&core - cores.data());
    pcb->estado = estadoFinal;
    pcb->cicloFim = cicloFim;
    if (mmu) {
        mmu->liberarProcesso(*pcb); // devolve as molduras ao terminar/abortar
    }
    fecharSegmento(idx, cicloFim);
    houvePreempcaoNucleo[idx] = false;
    core.desalocarProcesso();
}

bool Kernel::temProcessosAtivos() const {
    if (!scheduler.vazio()) {
        return true;
    }

    for (int k = 0; k < numCores; ++k) {
        if (!cores[k].estaLivre() || cores[k].emStall() || ciclosTrocaRestantes[k] > 0) {
            return true;
        }
    }

    return false;
}

// Executa 1 ciclo de clock global em lockstep
void Kernel::executarPasso() {
    const uint32_t qEf = std::max<uint32_t>(1U, scheduler.getQuantum());
    std::vector<PCB*> preemptadosNoTick;

    auto preemptarNoNucleo = [&](int idx, CPU& core, PCB* proc) {
        core.salvarContexto(*proc);
        fecharSegmento(idx, tickGlobal + 1);
        core.desalocarProcesso();
        proc->estado = EstadoProcesso::PRONTO;
        proc->quantumUsado = 0;
        houvePreempcaoNucleo[idx] = true;
        preemptadosNoTick.push_back(proc);
    };

    // Itera por cada núcleo de 0 até numCores - 1 de forma síncrona
    for (int i = 0; i < numCores; ++i) {
        CPU& core = cores[i];

        // a) Núcleo cumprindo ciclos restantes de troca de contexto
        if (ciclosTrocaRestantes[i] > 0) {
            ciclosTrocaRestantes[i]--;
            contadoresNucleo[i].ciclosTroca++;
            continue;
        }

        // b) Núcleo em stall (espera de memória/disco)
        if (core.emStall()) {
            core.decrementarStall();
            if (PCB* p = core.getProcessoAtual()) {
                p->ciclosStall++;
                contadoresNucleo[i].ciclosStall++;
                if (!core.emStall()) {
                    if (core.isHalted()) {
                        core.salvarContexto(*p);
                        encerrarProcesso(core, p, EstadoProcesso::FINALIZADO, tickGlobal + 1);
                    } else if (scheduler.devePreemptar(*p)) {
                        preemptarNoNucleo(i, core, p);
                    } else if (scheduler.getModo() == Modo::PREEMPTIVO && p->quantumUsado >= qEf) {
                        p->quantumUsado = 0;
                    }
                }
            }
            continue;
        }

        // c) Núcleo livre: despacha o próximo processo da fila de prontos
        if (core.estaLivre() && !scheduler.vazio()) {
            PCB* proximo = scheduler.proximo(tickGlobal);
            if (proximo != nullptr) {
                if (!proximo->jaDespachado) {
                    proximo->jaDespachado = true;
                    proximo->cicloInicio = tickGlobal;
                }

                contadoresNucleo[i].despachos++;
                if (houvePreempcaoNucleo[i] &&
                    ultimoPidNucleo[i] != -1 &&
                    ultimoPidNucleo[i] != proximo->pid) {
                    contadoresNucleo[i].trocasContexto++;
                    proximo->trocasContexto++;
                    ciclosTrocaRestantes[i] = custoTrocaContexto;
                }
                houvePreempcaoNucleo[i] = false;
                ultimoPidNucleo[i] = proximo->pid;

                segmentos.push_back({i, proximo->pid, tickGlobal, tickGlobal});
                segmentoAberto[i] = static_cast<int>(segmentos.size()) - 1;

                core.restaurarContexto(*proximo);

                if (ciclosTrocaRestantes[i] > 0) {
                    ciclosTrocaRestantes[i]--;
                    contadoresNucleo[i].ciclosTroca++;
                    continue;
                }
            }
        }

        // d) Núcleo com processo alocado: executa 1 instrução
        if (!core.estaLivre()) {
            PCB* atual = core.getProcessoAtual();
            atual->ciclosExecucao++;
            atual->quantumUsado++;
            contadoresNucleo[i].ciclosExecucao++;

            try {
                // Proteção contra loops infinitos
                if (atual->instrucoesExecutadas >= limiteInstrucoesPorJob) {
                    encerrarProcesso(core, atual, EstadoProcesso::ABORTADO, tickGlobal + 1);
                    continue;
                }

                // Executa 1 ciclo completo de instrução no núcleo
                core.setTick(tickGlobal);
                core.step();
                atual->instrucoesExecutadas++;

                // Faltas de página geradas pela instrução (busca e/ou dados):
                // o núcleo fica em stall pelos ciclos devolvidos pela MMU.
                const uint32_t penalidade = core.getUltimaPenalidade();

                if (penalidade > 0) {
                    core.adicionarStall(penalidade);
                } else if (core.isHalted()) {
                    core.salvarContexto(*atual);
                    encerrarProcesso(core, atual, EstadoProcesso::FINALIZADO, tickGlobal + 1);
                } else if (scheduler.devePreemptar(*atual)) {
                    preemptarNoNucleo(i, core, atual);
                } else if (scheduler.getModo() == Modo::PREEMPTIVO && atual->quantumUsado >= qEf) {
                    atual->quantumUsado = 0;
                }
            } catch (const std::exception&) {
                // Erro em tempo de execução (ex: opcode inválido ou SEGFAULT da MMU)
                core.salvarContexto(*atual);
                encerrarProcesso(core, atual, EstadoProcesso::ABORTADO, tickGlobal + 1);
            }
        }
    }

    // 1) Tempo de espera (TE_i): somente processos que permaneceram na fila neste tick
    for (PCB* pcb : scheduler.getFila()) {
        pcb->ciclosEspera++;
    }

    // 2) Avança o relógio global
    tickGlobal++;

    // 3) Envelhecimento na fila de prontos
    scheduler.envelhecer(tickGlobal);

    // 4) Devolve os processos preemptados neste tick
    for (PCB* p : preemptadosNoTick) {
        scheduler.devolver(p, tickGlobal);
    }
}

void Kernel::rodarSimulacao() {
    while (temProcessosAtivos()) {
        executarPasso();
    }
}
