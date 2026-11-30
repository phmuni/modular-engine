# Versão do TCC

Branch `tcc`: o motor descrito no TCC (commit `03bbd70`), mais o teste de desempenho. O motor em si não foi alterado.

## Requisitos
CMake 3.14+, compilador C++17, Git e internet na primeira configuração (SDL 3.2.14, GLM 1.0.1 e nlohmann_json 3.11.3 são baixados via CPM). GLAD, Dear ImGui, stb_image, tinygltf e tinyobjloader estão em `external/`.
No Linux, instale também os pacotes de desenvolvimento de OpenGL e os exigidos pelo SDL3.

## Compilar (Windows, Linux e macOS)
    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build --config Release -j

O executável sai em `bin/`.

## Executar
    ./bin/engine                                   # jogo de exemplo (F2 abre o editor)
    ./bin/engine --benchmark --no-vsync --fullscreen --out run1

## Teste de desempenho
Cena: um quadro parado do jogo de exemplo (2 luzes direcionais e 1 focal, nave, 12 invasores e 2 projéteis, sem texturas) com 100.000 partículas. Após 15 s de aquecimento, mede o tempo de cada quadro por 60 s (`--seconds` muda) e fecha. Gera `run1.txt` (resumo: GPU, resolução, VSync, FPS médio, desvio, percentis) e `run1.csv` (todos os quadros).

Sem `--no-vsync` o VSync fica ligado e o FPS é limitado pela taxa do monitor. Rode 5 vezes, com `--out run1` ... `run5`, com o computador sem outros programas abertos.
