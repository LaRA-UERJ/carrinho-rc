# Astro

Carrinho 4x4 controlado por um ESP32. Ele cria a própria rede Wi-Fi e serve um painel de controle para o celular ou o PC,
e também aceita um controle de videogame pareado direto por Bluetooth.

![Painel de controle do Astro com o acelerador em 72%, a direção em 38% para a direita e um controle Switch Pro conectado ao carrinho](docs/painel.png)

*O painel que o ESP32 serve em `192.168.4.1`, renderizado a partir dos arquivos de `software/astro/data/`. A imagem usa um estado simulado: acelerador em 72%, direção em 38% para a direita e um controle Switch Pro pareado.*

## Hardware

| Peça | Detalhe |
| --- | --- |
| Placa | ESP32-32D (ESP32-D0WD-V3, 4 MB de flash). USB pelo CP2102: no Windows, driver Silicon Labs CP210x |
| Motores | 4 motores DC de 12 V, dois por lado |
| Driver | Ponte H L298N, um canal por lado |
| Bateria | Lítio 3S3P: 11,1 V nominal, 12,6 V cheia, cerca de 9 V vazia |
| Buzina | Buzzer no GPIO 23 |
| Sensor | HC-SR04, ligado e com os pinos reservados, mas ainda sem uso no código |
| Outros | Resistores de 1 kΩ e 2 kΩ (divisor do Echo), protoboard e jumpers |

O esquema em `hardware/cad/` já é a próxima versão do carrinho: duas L298N, uma por lado, e motores com encoder.
O firmware ainda usa uma ponte H só e não lê os encoders.

![Esquema no Fritzing: ESP32 de 38 pinos, duas pontes H L298N, quatro motores com encoder, HC-SR04, buzzer e bateria 3S3P](hardware/fotos-videos/conexões_cad_2pontes_encoder.png)

## Ligações

### Alimentação

A bateria alimenta tudo. O positivo vai no borne de 12 V da ponte H e o negativo no GND comum.
O regulador de 5 V da própria ponte H (78M05) alimenta o ESP32 pelo pino **VIN**, nunca pelo 3V3,
e dessa mesma linha saem o VCC do sensor e do buzzer. Todos os GNDs ficam na mesma trilha.

Como o L298N derruba cerca de 2 V, os motores recebem de 7 V a 10,5 V, conforme a carga da bateria.

Antes de ligar:

- O jumper de 12 V da ponte H precisa estar no lugar. É ele que liga o regulador de 5 V; sem ele o ESP32 fica sem energia.
- Não use bateria 4S. Cheia, a 3S já passa um pouco dos 12 V recomendados.
- O regulador aguenta uns 500 mA e esquenta, e o Wi-Fi do ESP32 puxa picos de 250 a 300 mA. Se o ESP32 reiniciar sozinho, troque por um step-down de 5 V ligado direto na bateria.
- Um capacitor de 470 a 1000 µF entre VIN e GND segura as quedas de tensão quando os motores arrancam.
- Desligue a bateria antes de gravar pelo USB. Nem toda DevKit tem o diodo que protege o computador.

### Motores

Os dois motores de cada lado ficam em paralelo: os da esquerda em OUT1/OUT2 e os da direita em OUT3/OUT4.
Os jumpers de ENA e ENB foram tirados para a velocidade ser controlada por PWM.

| ESP32 | L298N |
| :---: | --- |
| GPIO 13 | ENA, velocidade do lado esquerdo |
| GPIO 14 | IN1, sentido do lado esquerdo |
| GPIO 27 | IN2, sentido do lado esquerdo |
| GPIO 26 | IN3, sentido do lado direito |
| GPIO 25 | IN4, sentido do lado direito |
| GPIO 33 | ENB, velocidade do lado direito |

No carrinho montado, frente e ré saíam trocadas, mas as curvas saíam certas. Em vez de refazer a fiação,
a constante `CORRIGIR_FRENTE_RE` do `astro.ino` troca os canais e inverte o sentido dos dois.
Na prática, o canal B move o lado esquerdo e o canal A o direito. A tabela acima é a ligação física, que não mudou.

### Sensor e buzzer

| Pino | ESP32 | Observação |
| --- | :---: | --- |
| HC-SR04 Trig | GPIO 4 | Ligação direta, reservado |
| HC-SR04 Echo | GPIO 35 | Divisor de tensão de 1 kΩ + 2 kΩ para o GND, reservado |
| Buzzer + | GPIO 23 | Buzina |

### Fios dos motores com encoder

Para o esquema novo. Cada motor tem seis fios, e as cores foram conferidas no motor montado.

| Cor | Função | Onde liga |
| --- | --- | --- |
| Vermelho | Motor + | Saída da ponte H |
| Preto | Motor − | Saída da ponte H |
| Azul | VCC do encoder | 3V3 do ESP32. Em 5 V, os sinais A/B sairiam em 5 V, e os pinos do ESP32 só aguentam 3,3 V |
| Verde | GND do encoder | GND comum |
| Amarelo | Sinal A | Entrada do ESP32 |
| Branco | Sinal B | Entrada do ESP32 |

## Gravando o firmware

1. Na Arduino IDE, em *Arquivo → Preferências → URLs adicionais*, adicione:
   ```text
   https://raw.githubusercontent.com/ricardoquesada/esp32-arduino-lib-builder/master/bluepad32_files/package_esp32_bluepad32_index.json
   ```
2. No Gerenciador de Placas, instale **esp32_bluepad32**.
3. Abra `software/astro/astro.ino`, escolha a placa **esp32_bluepad32 → ESP32 Dev Module** e grave.

Com a placa ESP32 comum o código também compila, só que sem o controle Bluetooth.

A página de controle está inteira no `pagina.h` e é gravada junto com o firmware, então não é preciso enviar nada para o LittleFS.
Os arquivos de `data/` são a mesma página separada em HTML, CSS e JS, que é mais fácil de editar.
Quem mudar a página precisa atualizar o `pagina.h` também.

## Pilotando

Ligue o carrinho, conecte na rede **Astro_Rc** (a senha está no `astro.ino`) e abra **http://192.168.4.1**.

| Entrada | O que faz |
| --- | --- |
| Analógico da esquerda | Acelerador: para cima é frente, para baixo é ré |
| Analógico da direita | Direção |
| `W` `A` `S` `D` ou setas | O mesmo, pelo teclado. `W` + `D` faz curva |
| Botão vermelho ou `Espaço` | Para tudo |
| Botão da buzina ou `F` | Buzina |

Quanto mais longe do centro, mais rápido o carrinho anda e mais fechada é a curva.
A página mistura os dois analógicos e manda a potência de cada lado em `/M?e=<esq>&d=<dir>`, de −1023 a 1023.

No celular, em pé, os analógicos ficam um embaixo de cada polegar. Deitado, o título e o status dividem uma linha para sobrar altura.
A área de toque de cada analógico é a coluna inteira, não só o círculo.

### Controle de videogame

O ESP32 recebe o controle por Bluetooth direto, sem passar pelo celular, usando a [Bluepad32](https://bluepad32.readthedocs.io/en/latest/plat_arduino/).
Funcionam Switch Pro, GameSir no modo Switch, Xbox Wireless, DualShock 4, DualSense e controles Bluetooth de Android, um por vez.

Para parear, ligue o carrinho e coloque o controle em modo de pareamento. No GameSir Nova Lite 2, use o modo Switch
(as combinações estão no [manual da GameSir](https://gamesir.com/support/manuals/gamesir-nova-lite2)).
O controle vibra quando conecta, a página mostra o nome dele e, depois da primeira vez, ele reconecta sozinho.

| Controle | O que faz |
| --- | --- |
| Analógico direito | Frente, ré e lados. Sozinho, anda a 35% |
| RT / ZR | Acelera até 100% |
| LT / ZL | Freia. Apertado até o fim, para (no Bluetooth direto, trava as rodas) |
| Botão de baixo (A no Xbox, B no Switch) | Buzina |
| Botão da direita (B no Xbox, A no Switch) | Parada de emergência |

Depois de uma parada de emergência, o carrinho só volta a andar quando o analógico e os gatilhos são soltos.
A velocidade só com o analógico é `VELOCIDADE_SO_ANALOGICO`, no `astro.ino` e no `script.js`.

Enquanto o controle pilota, ele tem prioridade sobre a página, mas o botão de parar da página continua valendo.
Com um controle conectado, o ESP32 para de procurar outros, porque a busca divide o rádio com o Wi-Fi.

Também dá para ligar o controle no celular ou no PC: a página lê pela Gamepad API do navegador.
Use o Chrome, porque o Firefox bloqueia controles em páginas `http://`, e aperte um botão do controle com a página aberta para o navegador enxergá-lo.
Esse caminho tem mais latência, já que cada comando passa pelo Wi-Fi.

## Segurança

- **Página.** Enquanto o carrinho anda ou a buzina toca, a página repete o comando a cada 150 ms. Se o ESP32 passar 500 ms sem receber nada, ele para os motores e desliga a buzina. A página também manda parar quando perde o foco.
- **Bluetooth.** Switch Pro e GameSir no modo Switch mandam dados o tempo todo. Se o carrinho ficar 300 ms sem notícia do controle, ele para, sem esperar o Bluetooth desistir da conexão. Se o controle desconectar, para também.
- **Diagnóstico.** Em http://192.168.4.1/diag aparecem o controle conectado, os pacotes por segundo, quantas vezes o sinal caiu e o motivo do último reinício. "QUEDA DE TENSAO (brownout)" quer dizer alimentação fraca (veja os cuidados com o regulador, em [Alimentação](#alimentação)).

## Ajustes

O PWM de cada lado vai de 0 a 1023 (10 bits) e acompanha o quanto o analógico foi empurrado.
`PWM_MINIMO`, no `astro.ino`, é a menor força que ainda tira as rodas do lugar. Com a bateria 3S, 400 deve bastar:
se o carrinho der tranco com o analógico pouco empurrado, diminua; se as rodas só chiarem, aumente.

## Arquivos

```text
carrinho-rc/
├── docs/
│   └── painel.png                     # Imagem do painel usada neste README
├── hardware/
│   ├── cad/
│   │   └── CONEXÃO DO CARRINHO RC - 2 pontes e encoder.fzz   # Esquema atual (Fritzing)
│   └── fotos-videos/
│       ├── astrofuncionando.mp4       # Vídeo do carrinho andando
│       ├── carcaça do astro com motores.jpeg
│       └── conexões_cad_2pontes_encoder.png                  # Imagem do esquema atual
├── legacy/                            # Esquema antigo (ESP32 de 30 pinos, uma L298N)
│   ├── CONEXÃO DO CARRINHO RC.fzz
│   └── conexões_cad.png
└── software/
    └── astro/
        ├── astro.ino                  # Firmware: Wi-Fi, servidor web, motores e Bluetooth
        ├── pagina.h                   # Página de controle embutida no firmware
        └── data/                      # A mesma página em arquivos separados, para editar
            ├── index.html
            ├── style.css
            └── script.js
```

---

Feito por [João Dias Stilben Teixeira](https://github.com/diasstilben).
