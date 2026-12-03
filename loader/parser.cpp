#include "parser.hpp"
#include "clock_core.hpp"
#include "metrics.hpp"
#include <fstream>
#include <sstream>
#include <iostream>
#include <algorithm>
#include <cctype>
#include <limits>

bool JobParser::carregarArquivo(const std::string& caminho, JobData& outJob) {
    std::ifstream arquivo(caminho);
    if (!arquivo.is_open()) {
        std::cerr << "Erro: Nao foi possivel abrir o arquivo " << caminho << std::endl;
        return false;
    }

    outJob.id = 0;
    outJob.nomeArquivo = caminho;
    outJob.instrucoes.clear();
    outJob.variaveis.clear();
    outJob.prioridade = 0;
    outJob.estimativa = 0;
    outJob.temPrioridade = false;
    outJob.temEstimativa = false;

    std::string linha;
    bool inDataSection = false;

    while (std::getline(arquivo, linha)) {
        // Remove comentarios (tudo a partir de //)
        size_t posComentario = linha.find("//");
        if (posComentario != std::string::npos) {
            linha = linha.substr(0, posComentario);
        }

        // Limpa espacos em branco nas pontas
        linha.erase(linha.begin(), std::find_if(linha.begin(), linha.end(), [](unsigned char ch) { return !std::isspace(ch); }));
        linha.erase(std::find_if(linha.rbegin(), linha.rend(), [](unsigned char ch) { return !std::isspace(ch); }).base(), linha.end());

        if (linha.empty()) {
            continue;
        }

        // Tratamento de diretivas iniciadas por '.'
        if (linha[0] == '.') {
            std::istringstream iss(linha);
            std::string diretiva;
            iss >> diretiva;

            if (diretiva == ".data" || diretiva == ".DATA") {
                std::string extra;
                if (iss >> extra) {
                    std::cerr << "[JobParser] Token extra na diretiva " << diretiva
                              << " no arquivo " << caminho << ": " << linha << std::endl;
                    return false;
                }
                inDataSection = true;
                continue;
            } else if (diretiva == ".text" || diretiva == ".TEXT") {
                std::string extra;
                if (iss >> extra) {
                    std::cerr << "[JobParser] Token extra na diretiva " << diretiva
                              << " no arquivo " << caminho << ": " << linha << std::endl;
                    return false;
                }
                inDataSection = false;
                continue;
            } else if (diretiva == ".priority" || diretiva == ".PRIORITY") {
                std::string valorStr, extra;
                if (!(iss >> valorStr) || (iss >> extra)) {
                    std::cerr << "[JobParser] Diretiva .priority invalida no arquivo "
                              << caminho << ": " << linha << std::endl;
                    return false;
                }
                try {
                    size_t pos = 0;
                    long long val = std::stoll(valorStr, &pos, 10);
                    if (pos != valorStr.size() ||
                        val < static_cast<long long>(std::numeric_limits<int>::min()) ||
                        val > static_cast<long long>(std::numeric_limits<int>::max())) {
                        std::cerr << "[JobParser] Valor invalido para .priority no arquivo "
                                  << caminho << ": " << linha << std::endl;
                        return false;
                    }
                    outJob.prioridade = static_cast<int>(val);
                    outJob.temPrioridade = true;
                } catch (const std::exception&) {
                    std::cerr << "[JobParser] Erro ao converter .priority no arquivo "
                              << caminho << ": " << linha << std::endl;
                    return false;
                }
                continue;
            } else if (diretiva == ".estimate" || diretiva == ".ESTIMATE") {
                std::string valorStr, extra;
                if (!(iss >> valorStr) || (iss >> extra) || valorStr.empty() || valorStr[0] == '-') {
                    std::cerr << "[JobParser] Diretiva .estimate invalida no arquivo "
                              << caminho << ": " << linha << std::endl;
                    return false;
                }
                try {
                    size_t pos = 0;
                    unsigned long long val = std::stoull(valorStr, &pos, 10);
                    if (pos != valorStr.size() || val < 1ULL ||
                        val > static_cast<unsigned long long>(std::numeric_limits<uint32_t>::max())) {
                        std::cerr << "[JobParser] Valor invalido para .estimate no arquivo "
                                  << caminho << ": " << linha << std::endl;
                        return false;
                    }
                    outJob.estimativa = static_cast<uint32_t>(val);
                    outJob.temEstimativa = true;
                } catch (const std::exception&) {
                    std::cerr << "[JobParser] Erro ao converter .estimate no arquivo "
                              << caminho << ": " << linha << std::endl;
                    return false;
                }
                continue;
            } else {
                std::cerr << "[JobParser] Diretiva desconhecida no arquivo "
                          << caminho << ": " << linha << std::endl;
                return false;
            }
        }

        if (!inDataSection) {
            // Le a instrucao (esperado um valor em Hexadecimal)
            try {
                size_t pos = 0;
                unsigned long val = std::stoul(linha, &pos, 16);
                if (pos != linha.size() || val > 0xFFFFUL) {
                    std::cerr << "[JobParser] Instrucao invalida no arquivo " << caminho << ": " << linha << std::endl;
                    return false;
                }
                uint16_t inst = static_cast<uint16_t>(val);
                outJob.instrucoes.push_back(inst);
            } catch (const std::exception&) {
                std::cerr << "[JobParser] Erro ao converter instrucao no arquivo " << caminho << ": " << linha << std::endl;
                return false;
            }
        } else {
            // Para as variaveis, assumimos o formato "endereco_relativo valor" ou apenas "valor"
            std::stringstream ss(linha);
            std::string part1, part2, extra;
            ss >> part1;

            try {
                if (ss >> part2) {
                    if (ss >> extra) {
                        std::cerr << "[JobParser] Variavel com tokens extras no arquivo " << caminho << ": " << linha << std::endl;
                        return false;
                    }
                    // Possui endereco e valor
                    size_t p1 = 0, p2 = 0;
                    unsigned long addrUl = std::stoul(part1, &p1, 16);
                    unsigned long valUl  = std::stoul(part2, &p2, 16);
                    if (p1 != part1.size() || p2 != part2.size() || addrUl > 0xFFFFUL || valUl > 0xFFFFUL) {
                        std::cerr << "[JobParser] Variavel invalida no arquivo " << caminho << ": " << linha << std::endl;
                        return false;
                    }
                    uint16_t addr = static_cast<uint16_t>(addrUl);
                    uint16_t val  = static_cast<uint16_t>(valUl);
                    outJob.variaveis.push_back({addr, val});
                } else {
                    // Possui so o valor: aloca no espaco seguro apos as instrucoes
                    // para evitar colisao com a memoria de codigo em 512
                    size_t p1 = 0;
                    unsigned long valUl = std::stoul(part1, &p1, 16);
                    if (p1 != part1.size() || valUl > 0xFFFFUL) {
                        std::cerr << "[JobParser] Variavel invalida no arquivo " << caminho << ": " << linha << std::endl;
                        return false;
                    }
                    uint16_t val  = static_cast<uint16_t>(valUl);
                    uint16_t addr = static_cast<uint16_t>(outJob.instrucoes.size() + outJob.variaveis.size());
                    outJob.variaveis.push_back({addr, val});
                }
            } catch (const std::exception&) {
                std::cerr << "[JobParser] Erro ao converter variavel no arquivo " << caminho << ": " << linha << std::endl;
                return false;
            }
        }
    }

    arquivo.close();
    return true;
}

int JobParser::lerDisco(uint16_t dadoBuscado, const std::vector<uint16_t>& disco) {
    // Simula a busca sequencial no disco
    // Cada setor lido adiciona uma penalidade de 50 ciclos de clock
    int setoresPercorridos = 0;
    
    for (uint16_t dado : disco) {
        setoresPercorridos++;
        if (dado == dadoBuscado) {
            break; // Dado encontrado
        }
    }
    
    // Registra a latência e o acesso no motor de relógio e na telemetria
    ClockCore::tickDisco(setoresPercorridos);
    MetricsTracker::registrarAcessoDisco();

    // Retorna o total de ciclos gastos na operacao
    return setoresPercorridos * 50;
}
