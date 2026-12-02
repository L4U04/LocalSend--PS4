# LocalSend PS4 (Homebrew nativo para Orbis OS / GoldHEN)

Reconstrucao nativa em **C++17** do protocolo **LocalSend v2.0** para **PlayStation 4 desbloqueado (GoldHEN / HEN)**, empacotavel como `.pkg` instalavel via **OpenOrbis PS4 Toolchain**.

## Recursos implementados
- **Descoberta automatica via Multicast UDP (`224.0.0.167:53317`)** compativel com LocalSend v2.0 (`announce`, `register`, `info`).
- **Servidor HTTP/1.1 na porta TCP `53317`**:
  - `GET /api/localsend/v2/info`
  - `POST /api/localsend/v2/register`
  - `POST /api/localsend/v2/prepare-upload` (suporte a Auto-Aceitar ou confirmacao manual via DualShock 4 `[X]` / `[O]` + PIN opcional)
  - `POST /api/localsend/v2/upload` (gravacao em streaming com buffer de 128 KB para arquivos multi-GB + verificacao SHA-256)
  - `POST /api/localsend/v2/cancel`
- **Roteamento inteligente para PS4**:
  - Arquivos `.pkg` enviados vao automaticamente para `/data/pkg/` (prontos para o **GoldHEN Package Installer**).
  - Demais arquivos vao para `/data/LocalSend/`.
- **Web Upload integrado (`http://<IP-DO-PS4>:53317/`)**: fallback direto pelo navegador caso o dispositivo remetente nao tenha o app LocalSend instalado.
- **Interface nativa 1920x1080 (SDL2 Software Renderer)** com fonte embutida e **notificacoes nativas do sistema PS4** (`sceKernelSendNotificationRequest`).

## Controles no DualShock 4
- **X (Cross):** Aceitar transferencia pendente (modo manual)
- **O (Circle):** Recusar transferencia pendente
- **Triangulo:** Alternar pasta destino (`Auto`, `/data/LocalSend`, `/data/pkg`)
- **Quadrado:** Alternar Auto-Aceitar (`ATIVADO` / `MANUAL`)
- **R1:** Reenviar anuncio multicast na rede local
- **OPTIONS:** Encerrar o aplicativo

## Como compilar o `.pkg`

### Opcao 1: Automatico via GitHub Actions
1. Suba o conteudo da pasta `localsend-ps4` na **raiz** de um repositorio no GitHub (garantindo `.github/workflows/build-ps4-pkg.yml` na raiz).
2. Abra a aba **Actions**, aguarde o workflow `Build LocalSend PS4 PKG` terminar e baixe o artefato `LocalSend-PS4-PKG`.

### Opcao 2: Localmente no Linux (Ubuntu / Mint / Debian)
```bash
sudo apt update && sudo apt install -y clang lld make
export OO_PS4_TOOLCHAIN=/caminho/para/OpenOrbis-PS4-Toolchain
chmod +x build.sh
./build.sh all
```
O pacote instalavel sera gerado em `dist/IV0000-LSND00001_00-LOCALSENDPS40000.pkg`.

### Opcao 3: Testar o servidor localmente no PC Linux
```bash
make linux
./build/localsend-ps4-linux
```

## Como instalar e usar no PS4 desbloqueado
1. Copie `IV0000-LSND00001_00-LOCALSENDPS40000.pkg` para um pendrive exFAT (ou via FTP do GoldHEN para `/data/pkg/`).
2. No PS4 com GoldHEN ativo, va em **Debug Settings -> Package Installer** e instale o `.pkg`.
3. Abra **LocalSend PS4** na tela inicial do PS4 (na mesma rede Wi-Fi/cabo do PC ou celular).
4. **Modo HTTP:** No app oficial do LocalSend (PC ou Android), abra **Configuracoes -> Servidor -> Criptografia** e desative temporariamente para enviar via HTTP, ou abra `http://<IP-DO-PS4>:53317/` direto no navegador.
