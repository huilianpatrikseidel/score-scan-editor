# Score Scan Editor

Aplicativo desktop nativo **C++20 + Gauderio UI Kit (`guik`)** sob licença **LGPL-3.0** (100% *clean-room*, Zero Qt) para digitalização, planificação geométrica 3D cilíndrica e restauração automática de partituras musicais, manuscritos e livros.

## Recursos

- **Importação direta de Imagens e PDFs:** JPEG, PNG, BMP, TIFF (ignorando orientação EXIF não confiável) e PDFs brutos via **PDFium** (BSD-3-Clause, carregamento dinâmico opcional em `vendor/pdfium`).
- **Orientação e Fatiamento de Lombada:** detecção automática `0° / 90° / 180° / 270°`, página simples vs. dupla (`L|R`) e corredor de tinta zero na lombada.
- **Planificação 3D pelos 4 Cantos da Área de Pauta + Splines Coons-Patch (Nós Variáveis):** alças arrastáveis nas 4 bordas (`2..24` nós por borda, duplo clique / `Ctrl+Clique` para adicionar, botão direito / `Alt+Clique` para remover) com lupa `4×` automática, grade interna `3×3`, trava anti-itálico ortogonal e extrapolação contínua preservando cabeçalhos, números de página e caixas de curiosidade.
- **Modos de Saída & Máscaras Automáticas:** Tons de Cinza Normalizado, P&B (`Sauvola` / `Wolf-Jolion`), Misto (caixas sombreadas preservadas em tons de cinza), limpeza automática de margens, corredores *entre sistemas* e *auto-despeckle*.
- **Check Layer (Raio-X) & Pincel Não-Destrutivo:** diagnóstico visual de resíduos quase-brancos e pincel `Limpar / Alt+Restaurar` com linhas retas (`Shift+Clique`).
- **Exportação Nativa PDF 1.7 & CLI Headless:** PDF único, um PDF por música (incluindo cortes verticais multi-obra na mesma página), imagens `PNG/JPG/TIFF` em `300/600 DPI` sem dupla recompressão e projeto não-destrutivo `.sse` (lê também `.sss` legados).

## Build

```powershell
# Opcional: baixar PDFium dinâmico (BSD-3-Clause) para importar PDFs brutos
powershell -ExecutionPolicy Bypass -File scripts/update-pdfium.ps1

# Configurar, compilar, rodar testes Catch2 + WCAG/Golden e empacotar Deploy/
powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Preset windows-clang-release -RunTests -Install
```

## CLI Headless

```powershell
.\Deploy\ScoreScanEditorCli.exe --input "pasta" --project "sessao.sse" --profile score --mode gray --dpi 300 --export-dir "saida" --export-mode images --image-format png --manifest-out "manifest.json"
```

## Licença

Distribuído sob **LGPL-3.0** (`LICENSE.txt`). Dependências externas: Gauderio UI Kit (`guik`), SDL3, FreeType, HarfBuzz, Yoga, nlohmann/json, stb (`Public Domain/MIT`) e PDFium (`BSD-3-Clause`, binário dinâmico separado).
