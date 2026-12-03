#include "scheduler.hpp"

#include <algorithm>
#include <cctype>
#include <limits>
#include <stdexcept>

namespace {

std::string minusculo(const std::string& s) {
    std::string out = s;
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

} // namespace

Scheduler::Scheduler(Politica pol, Modo m, uint32_t q, uint32_t aging)
    : politica(pol),
      modo(m),
      quantum(q),
      intervaloAging(aging) {}

Politica Scheduler::politicaDeTexto(const std::string& texto) {
    const std::string t = minusculo(texto);
    if (t == "fcfs") return Politica::FCFS;
    if (t == "sjn") return Politica::SJN;
    if (t == "rr") return Politica::RR;
    if (t == "prio" || t == "prioridade") return Politica::PRIORIDADE;
    throw std::invalid_argument("Politica de escalonamento desconhecida: " + texto +
                                " (use fcfs, sjn, rr ou prio)");
}

Modo Scheduler::modoDeTexto(const std::string& texto) {
    const std::string t = minusculo(texto);
    if (t == "np") return Modo::NAO_PREEMPTIVO;
    if (t == "p") return Modo::PREEMPTIVO;
    throw std::invalid_argument("Modo de escalonamento desconhecido: " + texto +
                                " (use np ou p)");
}

const char* Scheduler::nomePolitica(Politica pol) {
    switch (pol) {
        case Politica::FCFS:       return "FCFS";
        case Politica::SJN:        return "SJN";
        case Politica::RR:         return "RR";
        case Politica::PRIORIDADE: return "PRIORIDADE";
    }
    return "FCFS";
}

const char* Scheduler::nomeModo(Modo m) {
    switch (m) {
        case Modo::NAO_PREEMPTIVO: return "NAO_PREEMPTIVO";
        case Modo::PREEMPTIVO:     return "PREEMPTIVO";
    }
    return "NAO_PREEMPTIVO";
}

uint32_t Scheduler::tempoRestante(const PCB& p) {
    return (p.estimativa > p.instrucoesExecutadas)
               ? (p.estimativa - p.instrucoesExecutadas)
               : 0U;
}

void Scheduler::inserirPorFaixaPrioridadeFim(PCB* pcb) {
    auto pos = std::find_if(fila.begin(), fila.end(), [&](const PCB* q) {
        return q->prioridadeEfetiva < pcb->prioridadeEfetiva;
    });
    fila.insert(pos, pcb);
}

void Scheduler::admitir(PCB* pcb, uint64_t tick) {
    if (pcb == nullptr) {
        throw std::invalid_argument("Scheduler::admitir: PCB nulo");
    }
    if (tick > 0) {
        throw std::logic_error("Scheduler::admitir: lote fechado exige admissao em tick == 0");
    }

    pcb->estado = EstadoProcesso::PRONTO;
    pcb->ultimoEntrouPronto = tick;
    pcb->quantumUsado = 0;
    pcb->prioridadeEfetiva = pcb->prioridadeBase;

    if (politica == Politica::PRIORIDADE) {
        auto pos = std::find_if(fila.begin(), fila.end(), [&](const PCB* q) {
            if (pcb->prioridadeEfetiva != q->prioridadeEfetiva) {
                return pcb->prioridadeEfetiva > q->prioridadeEfetiva;
            }
            return pcb->pid < q->pid;
        });
        fila.insert(pos, pcb);
    } else {
        auto pos = std::find_if(fila.begin(), fila.end(), [&](const PCB* q) {
            return pcb->pid < q->pid;
        });
        fila.insert(pos, pcb);
    }
}

PCB* Scheduler::proximo(uint64_t tick) {
    (void)tick;
    if (fila.empty()) {
        return nullptr;
    }

    auto it = fila.begin();

    switch (politica) {
        case Politica::FCFS:
        case Politica::RR:
            it = fila.begin();
            break;

        case Politica::SJN:
            if (modo == Modo::NAO_PREEMPTIVO) {
                it = std::min_element(fila.begin(), fila.end(), [](const PCB* a, const PCB* b) {
                    if (a->estimativa != b->estimativa) {
                        return a->estimativa < b->estimativa;
                    }
                    return a->pid < b->pid;
                });
            } else {
                it = std::min_element(fila.begin(), fila.end(), [](const PCB* a, const PCB* b) {
                    const uint32_t ra = tempoRestante(*a);
                    const uint32_t rb = tempoRestante(*b);
                    if (ra != rb) {
                        return ra < rb;
                    }
                    return a->pid < b->pid;
                });
            }
            break;

        case Politica::PRIORIDADE:
            if (modo == Modo::NAO_PREEMPTIVO) {
                it = std::min_element(fila.begin(), fila.end(), [](const PCB* a, const PCB* b) {
                    if (a->prioridadeEfetiva != b->prioridadeEfetiva) {
                        return a->prioridadeEfetiva > b->prioridadeEfetiva;
                    }
                    return a->pid < b->pid;
                });
            } else {
                // Em modo preemptivo, preserva a ordem RR dentro da maior prioridadeEfetiva
                it = std::min_element(fila.begin(), fila.end(), [](const PCB* a, const PCB* b) {
                    return a->prioridadeEfetiva > b->prioridadeEfetiva;
                });
            }
            break;
    }

    PCB* escolhido = *it;
    fila.erase(it);

    escolhido->quantumUsado = 0;
    if (politica == Politica::PRIORIDADE) {
        escolhido->prioridadeEfetiva = escolhido->prioridadeBase;
    }

    return escolhido;
}

void Scheduler::devolver(PCB* pcb, uint64_t tick) {
    if (pcb == nullptr) {
        throw std::invalid_argument("Scheduler::devolver: PCB nulo");
    }

    pcb->estado = EstadoProcesso::PRONTO;
    pcb->quantumUsado = 0;
    pcb->ultimoEntrouPronto = tick;
    pcb->prioridadeEfetiva = pcb->prioridadeBase;

    if (politica == Politica::PRIORIDADE) {
        inserirPorFaixaPrioridadeFim(pcb);
    } else {
        fila.push_back(pcb);
    }
}

bool Scheduler::devePreemptar(const PCB& rodando) const {
    if (modo == Modo::NAO_PREEMPTIVO) {
        return false;
    }

    const uint32_t qEf = std::max<uint32_t>(1U, quantum);
    if (rodando.quantumUsado < qEf || fila.empty()) {
        return false;
    }

    switch (politica) {
        case Politica::FCFS:
        case Politica::RR:
            return true;

        case Politica::SJN: {
            const uint32_t restRodando = tempoRestante(rodando);
            for (const PCB* q : fila) {
                const uint32_t restQ = tempoRestante(*q);
                if (restQ < restRodando || (restQ == restRodando && q->pid < rodando.pid)) {
                    return true;
                }
            }
            return false;
        }

        case Politica::PRIORIDADE: {
            int maiorPrioFila = fila.front()->prioridadeEfetiva;
            for (const PCB* q : fila) {
                if (q->prioridadeEfetiva > maiorPrioFila) {
                    maiorPrioFila = q->prioridadeEfetiva;
                }
            }
            return maiorPrioFila >= rodando.prioridadeBase;
        }
    }

    return false;
}

void Scheduler::envelhecer(uint64_t tick) {
    if (politica != Politica::PRIORIDADE || intervaloAging == 0 || fila.empty()) {
        return;
    }

    std::vector<PCB*> porPid = fila;
    std::sort(porPid.begin(), porPid.end(),
              [](const PCB* a, const PCB* b) { return a->pid < b->pid; });

    for (PCB* p : porPid) {
        if (tick > p->ultimoEntrouPronto &&
            ((tick - p->ultimoEntrouPronto) % intervaloAging == 0)) {
            auto it = std::find(fila.begin(), fila.end(), p);
            if (it != fila.end()) {
                fila.erase(it);
                if (p->prioridadeEfetiva < std::numeric_limits<int>::max()) {
                    p->prioridadeEfetiva++;
                }
                inserirPorFaixaPrioridadeFim(p);
            }
        }
    }
}
