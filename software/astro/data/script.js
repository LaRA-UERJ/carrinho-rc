// =====================================
// CONEXÃO COM O ESP32
// =====================================
function atualizarStatus(conectado) {
    let statusText = document.getElementById('status-texto');
    if(conectado) {
        statusText.innerText = 'Online';
        statusText.className = 'conectado';
    } else {
        statusText.innerText = 'Desconectado';
        statusText.className = 'desconectado';
    }
}

// Envia um comando ao ESP32. Sempre resolve (nunca rejeita), mesmo com erro.
function comando(cmd) {
    return fetch('/' + cmd, { signal: AbortSignal.timeout(1000) })
        .then(response => {
            if(response.ok) atualizarStatus(true);
        })
        .catch(e => {
            atualizarStatus(false);
        });
}

// O ping também conta qual controle Bluetooth está ligado direto no carrinho
// (o ESP responde o nome do modelo, ou vazio se não tiver nenhum)
let controleNoCarrinho = '';
function ping() {
    fetch('/ping', { signal: AbortSignal.timeout(1000) })
        .then(r => {
            if (!r.ok) throw new Error('ping');
            atualizarStatus(true);
            return r.text();
        })
        .then(t => { controleNoCarrinho = t.trim(); })
        .catch(() => atualizarStatus(false));
}
setInterval(ping, 1500);

// =====================================
// AJUSTES DO CONTROLE
// =====================================
// Enquanto o carrinho anda (ou a buzina toca), o comando é repetido a cada
// INTERVALO_REPETICAO ms. O ESP32 desliga tudo sozinho se ficar 500ms sem
// receber a repetição: se a conexão cair, o carrinho para em vez de seguir andando.
const INTERVALO_REPETICAO = 150;

// Folga no centro do analógico (0.12 = 12% do curso): evita que o carrinho
// fique "arrastando" quando o dedo está quase no meio.
const ZONA_MORTA = 0.12;

// Na ré, virar para a direita leva a TRASEIRA para a direita, como num carro
// de verdade. Mude para false se preferir o jeito "tanque" (inverte).
const RE_COMO_CARRO = true;

// Pelo teclado, W + A/D faz uma curva aberta em vez de girar no lugar.
// (0 = nem vira, 1 = curva bem fechada)
const CURVA_TECLADO = 0.6;

// =====================================
// ESTADO
// =====================================
let analogico = { acel: 0, dir: 0 };   // -1..1 vindo dos analógicos da tela
let teclasSeguras = new Set();         // 'F', 'B', 'L', 'R' seguras no teclado
let controle = { acel: 0, dir: 0, escala: 1 };  // -1..1 vindo do controle físico (gamepad); escala = RT/LT
let controleTravado = false;           // depois de um "parar", espera o controle voltar ao centro
let motores = { esq: 0, dir: 0 };      // potência calculada: -1023 (ré) .. 1023 (frente)
let enviado = { esq: 0, dir: 0 };      // último valor mandado ao ESP32
let envioPendente = false;
let buzinaLigada = false;

function limitar(v) { return Math.max(-1, Math.min(1, v)); }

// Junta acelerador + direção numa potência para cada lado do carrinho
// (mistura "arcade" para tração diferencial, igual tanque/skid-steer).
function calcularMotores() {
    let tecladoY = (teclasSeguras.has('F') ? 1 : 0) - (teclasSeguras.has('B') ? 1 : 0);
    let tecladoX = (teclasSeguras.has('R') ? 1 : 0) - (teclasSeguras.has('L') ? 1 : 0);
    if (tecladoY !== 0) tecladoX *= CURVA_TECLADO;

    let y = limitar(analogico.acel + tecladoY + controle.acel);   // + frente / - ré
    let x = limitar(analogico.dir + tecladoX + controle.dir);     // + direita / - esquerda
    if (RE_COMO_CARRO && y < 0) x = -x;

    let esq = y + x;
    let dir = y - x;
    // Se algum lado passou de 100%, reduz os dois na mesma proporção
    let maior = Math.max(1, Math.abs(esq), Math.abs(dir));
    // Velocidade do controle físico: só o analógico = devagar, RT acelera, LT freia
    let escala = controle.escala;
    // Arredonda em passos de 2% para não mandar comando a cada pixel
    let passo = v => Math.round(v / maior * escala * 50) / 50;
    return {
        y, x,
        esq: Math.round(passo(esq) * 1023),
        dir: Math.round(passo(dir) * 1023)
    };
}

function atualizarMotores() {
    let r = calcularMotores();
    motores = { esq: r.esq, dir: r.dir };
    mostrarTelemetria(r);
    enviarMotores(false);
}

// Manda a potência atual. Só um pedido por vez: se o valor mudar enquanto
// espera a resposta, o mais novo é mandado assim que ela chegar.
function enviarMotores(repetir) {
    if (envioPendente) return;
    let { esq, dir } = motores;
    let mudou = esq !== enviado.esq || dir !== enviado.dir;
    let andando = esq !== 0 || dir !== 0;
    if (!mudou && !(repetir && andando)) return;

    envioPendente = true;
    enviado = { esq, dir };
    comando(andando ? `M?e=${esq}&d=${dir}` : 'S').finally(() => {
        envioPendente = false;
        enviarMotores(false);
    });
}

setInterval(() => {
    enviarMotores(true);
    if (buzinaLigada) comando('H');
}, INTERVALO_REPETICAO);

// =====================================
// TELEMETRIA NA TELA
// =====================================
function mostrarBarra(id, valor) {
    let el = document.getElementById(id);
    let largura = Math.abs(valor) / 1023 * 50;   // metade da barra = 100%
    el.style.width = largura + '%';
    el.style.left = (valor >= 0 ? 50 : 50 - largura) + '%';
    el.classList.toggle('re', valor < 0);
}

function mostrarTelemetria(r) {
    let acel = document.getElementById('valor-acel');
    acel.innerText = (r.y > 0 ? '▲ ' : r.y < 0 ? '▼ ' : '') + Math.round(Math.abs(r.y) * 100) + '%';
    acel.classList.toggle('re', r.y < 0);

    // mostra a direção como o usuário mexeu (antes da inversão da ré)
    let xTela = (RE_COMO_CARRO && r.y < 0) ? -r.x : r.x;
    document.getElementById('valor-dir').innerText =
        (xTela < 0 ? '◀ ' : '') + Math.round(Math.abs(xTela) * 100) + '%' + (xTela > 0 ? ' ▶' : '');

    mostrarBarra('barra-esq', r.esq);
    mostrarBarra('barra-dir', r.dir);

    // Pelo teclado ou pelo controle físico, a manopla da tela também se mexe
    let tecladoY = (teclasSeguras.has('F') ? 1 : 0) - (teclasSeguras.has('B') ? 1 : 0);
    let tecladoX = (teclasSeguras.has('R') ? 1 : 0) - (teclasSeguras.has('L') ? 1 : 0);
    stickAcel.mostrar(-limitar(tecladoY + controle.acel));
    stickDir.mostrar(limitar(tecladoX + controle.dir));
}

// =====================================
// ANALÓGICOS DA TELA (mouse e toque)
// =====================================
// eixo 'y' = só sobe/desce (acelerador), 'x' = só esquerda/direita (direção).
// Cada analógico segue o seu próprio dedo, então dá para usar os dois juntos.
function criarAnalogico(id, eixo, aoMover) {
    let base = document.getElementById(id);
    let manopla = base.querySelector('.manopla');
    // Área de toque: a coluna inteira (rótulo + analógico + valor), não só o
    // círculo, para o polegar não "errar" o analógico no celular
    let zona = base.closest('.stick-area');
    let dedo = null;

    function curso() {
        // até onde o centro da manopla pode ir a partir do centro da base
        return (base.clientWidth - manopla.offsetWidth) / 2;
    }

    function posicionar(px) {
        manopla.style.transform = eixo === 'y' ? `translate(0, ${px}px)` : `translate(${px}px, 0)`;
    }

    function mover(e) {
        let r = base.getBoundingClientRect();
        // 100% é com o dedo perto da borda do círculo: curso maior = controle mais fino
        let alcance = r.width * 0.42;
        let d = eixo === 'y'
            ? e.clientY - (r.top + r.height / 2)
            : e.clientX - (r.left + r.width / 2);
        let v = Math.max(-1, Math.min(1, d / alcance));   // -1..1
        posicionar(v * curso());

        if (Math.abs(v) < ZONA_MORTA) v = 0;
        else v = Math.sign(v) * (Math.abs(v) - ZONA_MORTA) / (1 - ZONA_MORTA);
        aoMover(eixo === 'y' ? -v : v);   // para cima = frente
    }

    function soltar() {
        if (dedo === null) return;
        if (zona.hasPointerCapture(dedo)) zona.releasePointerCapture(dedo);
        dedo = null;
        base.classList.remove('ativo');
        posicionar(0);   // volta ao centro (a transição do CSS deixa suave)
        aoMover(0);
    }

    zona.addEventListener('pointerdown', (e) => {
        if (dedo !== null) return;   // já tem um dedo nesse analógico
        e.preventDefault();
        dedo = e.pointerId;
        // Continua recebendo o movimento mesmo se o dedo sair da área
        zona.setPointerCapture(dedo);
        base.classList.add('ativo');
        mover(e);
    });
    zona.addEventListener('pointermove', (e) => {
        if (e.pointerId === dedo) mover(e);
    });
    let fim = (e) => { if (e.pointerId === dedo) soltar(); };
    zona.addEventListener('pointerup', fim);
    zona.addEventListener('pointercancel', fim);
    zona.addEventListener('lostpointercapture', fim);
    zona.addEventListener('contextmenu', (e) => e.preventDefault());

    return {
        soltar,
        // usado pelo teclado: mostra a posição sem ninguém tocar
        mostrar(v) { if (dedo === null) posicionar(v * curso()); }
    };
}

let stickAcel = criarAnalogico('stick-acel', 'y', (v) => { analogico.acel = v; atualizarMotores(); });
let stickDir  = criarAnalogico('stick-dir',  'x', (v) => { analogico.dir = v;  atualizarMotores(); });

// =====================================
// PARAR E BUZINA
// =====================================
function pararMovimento() {
    teclasFisicas = {};
    teclasSeguras.clear();
    controle = { acel: 0, dir: 0, escala: 1 };
    controleTravado = true;   // o controle físico só volta a mandar depois de soltar tudo
    stickAcel.soltar();
    stickDir.soltar();
    analogico = { acel: 0, dir: 0 };
    atualizarMotores();
    comando('S');   // manda já, sem esperar a fila
}

function ligarBuzina() {
    if (buzinaLigada) return;
    buzinaLigada = true;
    destacar('btn-H');
    comando('H');
}

function desligarBuzina() {
    if (!buzinaLigada) return;
    buzinaLigada = false;
    removerDestaque('btn-H');
    comando('Q'); // Q de Quiet / Silêncio
}

// Se a página perder o foco (trocou de aba/app, tela apagou), para tudo:
// nesses casos o navegador nunca entrega o "soltar" da tecla ou do dedo.
function pararTudo() {
    pararMovimento();
    desligarBuzina();
}
window.addEventListener('blur', pararTudo);
document.addEventListener('visibilitychange', () => {
    if (document.hidden) pararTudo();
});

function destacar(idElemento) {
    let el = document.getElementById(idElemento);
    if(el) el.classList.add('pressionado');
}

function removerDestaque(idElemento) {
    let el = document.getElementById(idElemento);
    if(el) el.classList.remove('pressionado');
}

// Botões de segurar (pointer = mouse e dedo do mesmo jeito)
function ligarBotao(id, aoPressionar, aoSoltar) {
    let el = document.getElementById(id);
    let pressionado = false;

    el.addEventListener('pointerdown', (e) => {
        e.preventDefault();
        el.setPointerCapture(e.pointerId);
        pressionado = true;
        aoPressionar();
    });

    let aoLiberar = () => {
        if (!pressionado) return; // pointerup e lostpointercapture chegam juntos
        pressionado = false;
        aoSoltar();
    };
    el.addEventListener('pointerup', aoLiberar);
    el.addEventListener('pointercancel', aoLiberar);
    el.addEventListener('lostpointercapture', aoLiberar);
    el.addEventListener('contextmenu', (e) => e.preventDefault());
}

ligarBotao('btn-S', () => { pararMovimento(); destacar('btn-S'); }, () => removerDestaque('btn-S'));
ligarBotao('btn-H', ligarBuzina, desligarBuzina);

// =====================================
// TECLADO (W, A, S, D / setas, Espaço para Freio e F para Buzina)
// =====================================
const TECLAS_MOVIMENTO = {
    'w': 'F', 'arrowup': 'F',
    's': 'B', 'arrowdown': 'B',
    'a': 'L', 'arrowleft': 'L',
    'd': 'R', 'arrowright': 'R'
};
let teclasFisicas = {};   // tecla -> comando, para W e ▲ não brigarem

function recalcularTeclas() {
    teclasSeguras = new Set(Object.values(teclasFisicas));
    atualizarMotores();
}

document.addEventListener('keydown', (e) => {
    let tecla = e.key.toLowerCase();
    let cmd = TECLAS_MOVIMENTO[tecla];

    if (cmd || tecla === ' ') e.preventDefault(); // Evita rolar a página
    // Ignora a auto-repetição do teclado: quem repete o comando é o setInterval.
    // (Assim o freio funciona mesmo com a tecla de movimento ainda segura.)
    if (e.repeat) return;

    if (cmd) {
        teclasFisicas[tecla] = cmd;
        recalcularTeclas();
    }

    // Barra de Espaço aciona o FREIO (Stop)
    if (tecla === ' ') {
        pararMovimento();
        destacar('btn-S');
    }

    // Tecla F aciona a BUZINA (Independente do movimento)
    if (tecla === 'f') ligarBuzina();
});

document.addEventListener('keyup', (e) => {
    let tecla = e.key.toLowerCase();

    if (TECLAS_MOVIMENTO[tecla] && tecla in teclasFisicas) {
        delete teclasFisicas[tecla];
        recalcularTeclas();
    }

    if (tecla === ' ') removerDestaque('btn-S');
    if (tecla === 'f') desligarBuzina();
});

// =====================================
// CONTROLE FÍSICO (gamepad): XInput, DInput, Switch Pro, GameSir...
// =====================================
// O navegador (Gamepad API) entrega qualquer controle ligado ao celular ou PC
// por Bluetooth, cabo USB ou receptor 2.4G. Controles XInput (Xbox e GameSir
// no modo Xbox/PC), Switch Pro e os de Android por Bluetooth chegam com o
// mapeamento "standard". Controles DInput genéricos podem chegar sem ele: aí
// os mesmos números são usados, que costumam bater, mas podem variar.
// Obs.: por privacidade, o navegador só mostra o controle depois que algum
// botão dele é apertado com a página aberta.
//
//   Analógico DIREITO: para onde o carrinho vai (frente, ré e lados), devagar
//   RT / ZR (gatilho direito): acelera, até a velocidade máxima
//   LT / ZL (gatilho esquerdo): freia (apertado até o fim = para)
//   Botão de baixo (A no Xbox, B no Switch): buzina
//   Botão da direita (B no Xbox, A no Switch): parada de emergência
// (mesmo jeito do controle Bluetooth ligado direto no carrinho, no astro.ino)
const ZONA_MORTA_CONTROLE = 0.15;     // analógicos físicos costumam ter folga ("drift")
const VELOCIDADE_SO_ANALOGICO = 0.35; // só com o analógico, anda a 35%; o RT leva até 100%
const FREIO_TOTAL = 0.9;              // LT acima de 90%: para

const MAPA = {          // índices do mapeamento "standard" (W3C)
    eixoX: 2,           // analógico direito, horizontal
    eixoY: 3,           // analógico direito, vertical (para cima = negativo)
    gatilhoFreio: 6,    // LT / ZL
    gatilhoAcel: 7,     // RT / ZR
    buzina: 0,          // botão de baixo
    emergencia: 1       // botão da direita
};

let botoesControle = { buzina: false, emergencia: false };
let controleMostrado = undefined;

function eixoControle(gp, i) {
    let v = gp.axes[i] || 0;
    if (Math.abs(v) < ZONA_MORTA_CONTROLE) return 0;
    return Math.sign(v) * (Math.abs(v) - ZONA_MORTA_CONTROLE) / (1 - ZONA_MORTA_CONTROLE);
}
function botaoControle(gp, i) {        // 0..1 (gatilhos são analógicos)
    let b = gp.buttons[i];
    return b ? (b.value || (b.pressed ? 1 : 0)) : 0;
}
function apertado(gp, i) {
    let b = gp.buttons[i];
    return !!(b && b.pressed);
}

function tipoControle(gp) {
    let id = gp.id.toLowerCase();
    if (/057e|pro controller|switch/.test(id)) return 'Switch Pro';
    if (/xinput|xbox|045e/.test(id)) return 'XInput';
    if (gp.mapping === 'standard') return 'Controle';
    return 'DInput';
}

// Mostra no topo o controle em uso: o ligado no celular/PC ou o ligado
// direto no carrinho por Bluetooth
function mostrarControle(gp) {
    let chave = gp ? 'gp:' + gp.id : 'bt:' + controleNoCarrinho;
    if (chave === controleMostrado) return;
    controleMostrado = chave;
    let caixa = document.getElementById('controle-box');
    let texto = document.getElementById('controle-texto');
    let principal, extra, dica;
    if (gp) {
        principal = tipoControle(gp); extra = ' conectado'; dica = gp.id;
    } else if (controleNoCarrinho) {
        principal = controleNoCarrinho; extra = ' no carrinho';
        dica = 'Controle Bluetooth ligado direto no carrinho: ' + controleNoCarrinho;
    } else {
        principal = 'Sem controle'; extra = '';
        dica = 'Pareie o controle com o carrinho ou ligue-o no celular e aperte um botão';
    }
    caixa.classList.toggle('ligado', !!(gp || controleNoCarrinho));
    // a parte "extra" fica num span à parte para sumir no celular deitado (falta espaço)
    texto.textContent = principal;
    if (extra) {
        let span = document.createElement('span');
        span.className = 'texto-extra';
        span.textContent = extra;
        texto.appendChild(span);
    }
    caixa.title = dica;
}

function lerControle() {
    let gp = Array.from(navigator.getGamepads ? navigator.getGamepads() : [])
        .find(g => g && g.connected) || null;
    mostrarControle(gp);

    let novo = { acel: 0, dir: 0, escala: 1 };
    let buzina = false, emergencia = false, freio = 0, acelerador = 0;
    if (gp) {
        let y = -eixoControle(gp, MAPA.eixoY);
        let x = eixoControle(gp, MAPA.eixoX);
        acelerador = botaoControle(gp, MAPA.gatilhoAcel);
        freio = botaoControle(gp, MAPA.gatilhoFreio);
        let escala = (VELOCIDADE_SO_ANALOGICO + (1 - VELOCIDADE_SO_ANALOGICO) * acelerador) * (1 - freio);
        if (freio < FREIO_TOTAL && (y !== 0 || x !== 0)) novo = { acel: y, dir: x, escala };
        buzina = apertado(gp, MAPA.buzina);
        emergencia = apertado(gp, MAPA.emergencia);
    }

    // Parada de emergência: para tudo na hora que aperta
    if (emergencia && !botoesControle.emergencia) { pararMovimento(); destacar('btn-S'); }
    if (!emergencia && botoesControle.emergencia) removerDestaque('btn-S');
    if (buzina && !botoesControle.buzina) ligarBuzina();
    if (!buzina && botoesControle.buzina) desligarBuzina();
    botoesControle = { buzina, emergencia };

    // Depois de um "parar" (emergência, botão da tela, troca de aba...), o controle
    // só volta a mandar movimento quando o analógico e os gatilhos voltam ao centro
    if (controleTravado) {
        if (emergencia || novo.acel !== 0 || novo.dir !== 0 || acelerador > 0.05 || freio > 0.05) {
            novo = { acel: 0, dir: 0, escala: 1 };
        } else {
            controleTravado = false;
        }
    }

    if (Math.abs(novo.acel - controle.acel) > 0.005 || Math.abs(novo.dir - controle.dir) > 0.005 ||
        Math.abs(novo.escala - controle.escala) > 0.005) {
        controle = novo;
        atualizarMotores();
    }
    requestAnimationFrame(lerControle);
}
requestAnimationFrame(lerControle);
