# Descrição da aplicação

A aplicação recupera e reproduz um vídeo 4K sem compressão (yuv420p, 3840×2160, 30 fps, 300 quadros) armazenado numa
**árvore B+** em disco (`arquivo.dat`, 7,6 GB), cujas folhas guardam o vídeo em blocos de 1024 bytes com chaves
sequenciais. O programa `recuperar` reconstrói o arquivo de duas formas: buscando chave a chave com a função de busca da
árvore e percorrendo a **lista encadeada das folhas**; as duas dão o mesmo SHA-256. O `player`, feito com **SDL2**,
lê cada quadro diretamente da árvore: um quadro corresponde a 12.150 chaves consecutivas, todas obtidas pela busca. Para
chegar a 30 fps numa máquina com menos RAM que o tamanho do arquivo, usamos um **cache de nós em tabela de dispersão**
(encadeamento separado, dispersão multiplicativa de Fibonacci, redimensionamento por fator de carga e expulsão **LRU** em
O(1) com lista duplamente encadeada). A busca continua idêntica à original, e o cache acerta 99,5% dos acessos. Usamos
também **três threads** que montam quadros em paralelo numa **fila circular** (produtor/consumidor com mutex e variável
de condição). A temporização segue o relógio: quadros atrasados são descartados para que o vídeo nunca fique em câmera
lenta.

Como funcionalidades extras, o player permite pausar, avançar e retroceder (setas, quadro a quadro, clique e arraste na
barra de progresso), tocar **de trás para frente**, mudar a **velocidade** (0,25× a 4×), ligar e desligar o loop e repetir
um **trecho A‑B**. Todos esses controles são modelados por uma mesma estrutura de sequência com aritmética modular. Uma
segunda instância da **tabela de dispersão LRU** funciona como **cache de quadros** compartilhado entre as threads, o que
entrega um quadro já visto em ~4 ms, contra 40 a 190 ms para remontá-lo pela árvore, e acelera o retrocesso e a
repetição de trechos. Há
**filtros de imagem** aplicados direto nos planos YUV: tons de cinza, negativo, sépia, detecção de bordas por **Sobel**,
desfoque 13×13 em O(1) por pixel (filtro separável com somas deslizantes) e brilho/contraste por tabela de consulta. A
**captura** salva o quadro em BMP, gerado à mão com conversão YUV→RGB BT.601, e há um painel com estatísticas dos caches
(acertos, colisões, fator de carga). O programa `exportar` grava um trecho em `.yuv` ou um quadro em `.bmp` lendo da
árvore só os quadros pedidos. O código, em C11, inclui 90 testes unitários e foi verificado com AddressSanitizer e UBSan.
