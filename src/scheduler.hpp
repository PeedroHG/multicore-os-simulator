#ifndef SCHEDULER_HPP
#define SCHEDULER_HPP

/**
 * ============================================================================
 * Scheduler — Subsistema de Escalonamento (Política Pura, sem laço próprio)
 * Responsável: Igor Peixoto (Pessoa 3)
 * ============================================================================
 *
 * Implementa a matriz 4 Políticas × 2 Modos (Seção 2.3 do Plano):
 *   - FCFS       (NP: ordem de chegada/PID | P: fila circular = RR)
 *   - SJN        (NP: menor estimativa     | P: SRTF na fronteira do quantum)
 *   - RR         (NP: Q = inf = FCFS       | P: fila circular com quantum Q)
 *   - PRIORIDADE (NP: maior prio efetiva   | P: RR por faixa + Aging)
 *
 * Convenções:
 *   - Lote fechado: todos os processos são admitidos exclusivamente em t = 0.
 *   - Maior valor numérico de prioridade = maior prioridade.
 *   - O envelhecimento (aging) incrementa prioridadeEfetiva a cada
 *     intervaloAging ciclos em PRONTO; ao ser despachado ou devolvido após
 *     preempção, prioridadeEfetiva retorna a prioridadeBase.
 */

#include "pcb.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

enum class Politica {
    FCFS,
    SJN,
    RR,
    PRIORIDADE
};

enum class Modo {
    NAO_PREEMPTIVO,
    PREEMPTIVO
};

class Scheduler {
public:
    Scheduler(Politica pol = Politica::FCFS,
              Modo modo = Modo::NAO_PREEMPTIVO,
              uint32_t quantum = 10,
              uint32_t intervaloAging = 50);

    // Helpers de conversão textual (CLI / logs / relatórios)
    static Politica politicaDeTexto(const std::string& texto);
    static Modo modoDeTexto(const std::string& texto);
    static const char* nomePolitica(Politica pol);
    static const char* nomeModo(Modo modo);

    // Consultas de configuração e estado da fila global de prontos
    Politica getPolitica() const { return politica; }
    Modo getModo() const { return modo; }
    uint32_t getQuantum() const { return quantum; }
    uint32_t getIntervaloAging() const { return intervaloAging; }
    bool vazio() const { return fila.empty(); }
    std::size_t tamanho() const { return fila.size(); }
    const std::vector<PCB*>& getFila() const { return fila; }

    /**
     * Admite um processo no lote inicial (estritamente em tick == 0).
     * @throws std::invalid_argument se pcb == nullptr.
     * @throws std::logic_error se tick > 0 (violação da regra de lote fechado).
     */
    void admitir(PCB* pcb, uint64_t tick = 0);

    /**
     * Seleciona e remove o próximo processo apto a executar segundo a política/modo,
     * ou retorna nullptr se a fila estiver vazia.
     */
    PCB* proximo(uint64_t tick = 0);

    /**
     * Reinsere na fila de prontos um processo preemptado ao fim do quantum.
     */
    void devolver(PCB* pcb, uint64_t tick);

    /**
     * Avalia, na fronteira entre instruções, se o processo em execução deve
     * sofrer preempção no tick atual.
     */
    bool devePreemptar(const PCB& rodando) const;

    /**
     * Aplica envelhecimento (aging) aos processos na fila de prontos
     * (ativo apenas quando politica == Politica::PRIORIDADE e intervaloAging > 0).
     */
    void envelhecer(uint64_t tick);

private:
    Politica politica;
    Modo modo;
    uint32_t quantum;
    uint32_t intervaloAging;
    std::vector<PCB*> fila;

    static uint32_t tempoRestante(const PCB& p);
    void inserirPorFaixaPrioridadeFim(PCB* pcb);
};

#endif // SCHEDULER_HPP
