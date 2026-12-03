// FabGL Emulator - serial ports.
//
// UART0 (GPIO 1/3) is the console of the emulated board: stdout/stdin of this process, shown by the frontend in its
// console window. The UART driver (fabgl::UARTStream, printf) always uses it.
// fabgl::SerialPort (comdrivers/serialport.cpp programs the UART registers) is replaced here: a port on the console
// pins goes to the console too; any other port (e.g. AnsiTerminal) goes to:
//   FABGL_EMU_SERIAL=shell   (default) a login shell of the Mac, on a pseudo terminal
//   FABGL_EMU_SERIAL=console the console
// Received bytes are delivered from a host thread as if they came from the UART interrupt (emu_runISR).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <util.h>
#include <sys/ioctl.h>

#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart.h"
#include "fabutils.h"
#include "comdrivers/serialport.h"

#include "emu_internal.h"


namespace {


// a byte stream: the console (stdin/stdout) or a pseudo terminal with a shell
struct Endpoint {
  int  rfd = -1;
  int  wfd = -1;
  bool isConsole = false;

  void write(uint8_t const * data, size_t len)
  {
    while (len) {
      auto r = ::write(wfd, data, len);
      if (r <= 0)
        return;
      data += r;
      len  -= r;
    }
  }
};


// receives from an endpoint and hands the bytes to the current consumer
struct Receiver {
  std::mutex              mutex;
  std::condition_variable cv;
  std::deque<uint8_t>     pending;
  fabgl::SerialPort *     port = nullptr;     // nullptr: the bytes stay in "pending" (UART driver)
};


Endpoint  s_console    { 0, 1, true };
Receiver  s_consoleRx;
bool      s_consoleThread = false;
std::mutex s_lock;
void    (*s_rxISR)(void *) = nullptr;   // fabgl::SerialPort::uart_isr


void deliverToPort(Receiver * rx);


void readerThread(Endpoint * ep, Receiver * rx, char const * name)
{
  pthread_setname_np(name);
  uint8_t buf[256];
  while (true) {
    auto n = ::read(ep->rfd, buf, sizeof(buf));
    if (n <= 0) {
      if (n < 0 && errno == EINTR)
        continue;
      return;   // closed (shell exited, or no console)
    }
    {
      std::lock_guard<std::mutex> lock(rx->mutex);
      rx->pending.insert(rx->pending.end(), buf, buf + n);
      // console without a reader of the UART driver: keep only the last bytes
      if (!rx->port && rx->pending.size() > 65536)
        rx->pending.erase(rx->pending.begin(), rx->pending.begin() + (rx->pending.size() - 65536));
    }
    rx->cv.notify_all();
    deliverToPort(rx);
  }
}


void startConsole()
{
  std::lock_guard<std::mutex> lock(s_lock);
  if (!s_consoleThread) {
    s_consoleThread = true;
    std::thread(readerThread, &s_console, &s_consoleRx, "emu console").detach();
  }
}


} // anonymous namespace


///////////////////////////////////////////////////////////////////////////////////////////////////
// UART driver (always the console)

static bool s_uartInstalled[UART_NUM_MAX];
static uint32_t s_uartBaud[UART_NUM_MAX] = { 115200, 115200, 115200 };

esp_err_t uart_driver_install(uart_port_t uart_num, int rx_buffer_size, int tx_buffer_size, int queue_size, void * uart_queue, int intr_alloc_flags)
{
  if (uart_num < 0 || uart_num >= UART_NUM_MAX)
    return ESP_ERR_INVALID_ARG;
  s_uartInstalled[uart_num] = true;
  startConsole();
  return ESP_OK;
}

esp_err_t uart_driver_delete(uart_port_t uart_num)
{
  if (uart_num >= 0 && uart_num < UART_NUM_MAX)
    s_uartInstalled[uart_num] = false;
  return ESP_OK;
}

bool uart_is_driver_installed(uart_port_t uart_num)
{
  return uart_num >= 0 && uart_num < UART_NUM_MAX && s_uartInstalled[uart_num];
}

esp_err_t uart_param_config(uart_port_t uart_num, const uart_config_t * uart_config)
{
  if (uart_num >= 0 && uart_num < UART_NUM_MAX)
    s_uartBaud[uart_num] = uart_config->baud_rate;
  return ESP_OK;
}

esp_err_t uart_set_pin(uart_port_t, int, int, int, int)                       { return ESP_OK; }
esp_err_t uart_set_line_inverse(uart_port_t, uint32_t)                        { return ESP_OK; }
esp_err_t uart_set_hw_flow_ctrl(uart_port_t, uart_hw_flowcontrol_t, uint8_t)  { return ESP_OK; }
esp_err_t uart_set_rts(uart_port_t, int)                                      { return ESP_OK; }
esp_err_t uart_set_dtr(uart_port_t, int)                                      { return ESP_OK; }
esp_err_t uart_wait_tx_done(uart_port_t, TickType_t)                          { return ESP_OK; }
void      uart_tx_wait_idle(uint8_t)                                          { }

esp_err_t uart_set_baudrate(uart_port_t uart_num, uint32_t baudrate)
{
  if (uart_num >= 0 && uart_num < UART_NUM_MAX)
    s_uartBaud[uart_num] = baudrate;
  return ESP_OK;
}

esp_err_t uart_get_baudrate(uart_port_t uart_num, uint32_t * baudrate)
{
  *baudrate = (uart_num >= 0 && uart_num < UART_NUM_MAX) ? s_uartBaud[uart_num] : 115200;
  return ESP_OK;
}

int uart_write_bytes(uart_port_t uart_num, const void * src, size_t size)
{
  s_console.write((uint8_t const *) src, size);
  return size;
}

int uart_read_bytes(uart_port_t uart_num, void * buf, uint32_t length, TickType_t ticks_to_wait)
{
  startConsole();
  auto & rx = s_consoleRx;
  std::unique_lock<std::mutex> lock(rx.mutex);
  if (rx.pending.empty() && ticks_to_wait) {
    if (ticks_to_wait == portMAX_DELAY)
      rx.cv.wait(lock, [&] { return !rx.pending.empty(); });
    else
      rx.cv.wait_for(lock, std::chrono::milliseconds(ticks_to_wait * portTICK_PERIOD_MS), [&] { return !rx.pending.empty(); });
  }
  uint32_t n = 0;
  auto p = (uint8_t *) buf;
  while (n < length && !rx.pending.empty()) {
    p[n++] = rx.pending.front();
    rx.pending.pop_front();
  }
  return n;
}

esp_err_t uart_get_buffered_data_len(uart_port_t uart_num, size_t * size)
{
  startConsole();
  std::lock_guard<std::mutex> lock(s_consoleRx.mutex);
  *size = s_consoleRx.pending.size();
  return ESP_OK;
}

esp_err_t uart_flush(uart_port_t uart_num)
{
  return uart_flush_input(uart_num);
}

esp_err_t uart_flush_input(uart_port_t uart_num)
{
  std::lock_guard<std::mutex> lock(s_consoleRx.mutex);
  s_consoleRx.pending.clear();
  return ESP_OK;
}


///////////////////////////////////////////////////////////////////////////////////////////////////
// SerialPort

namespace {

struct PortLink {
  Endpoint * endpoint = nullptr;
  Receiver * rx       = nullptr;
  pid_t      shellPID = 0;
};

std::map<fabgl::SerialPort const *, PortLink> s_links;


Endpoint * startShell(Receiver ** rx, pid_t * pid)
{
  int master;
  struct winsize ws = { 25, 80, 0, 0 };
  pid_t p = forkpty(&master, nullptr, nullptr, &ws);
  if (p < 0)
    return nullptr;
  if (p == 0) {
    // child
    setenv("TERM", "xterm", 1);
    char const * shell = getenv("SHELL");
    if (!shell || !*shell)
      shell = "/bin/zsh";
    char const * home = getenv("HOME");
    if (home)
      chdir(home);
    execl(shell, shell, "-l", (char *) nullptr);
    _exit(127);
  }
  auto ep = new Endpoint { master, master, false };
  *rx = new Receiver;
  *pid = p;
  std::thread(readerThread, ep, *rx, "emu serial").detach();
  return ep;
}


struct Delivery {
  fabgl::SerialPort * port;
  Receiver *          rx;
};

} // anonymous namespace


namespace fabgl {


SerialPort::SerialPort()
  : m_initialized(false),
    m_RTSStatus(true),
    m_DTRStatus(true),
    m_flowControl(FlowControl::None),
    m_sentXOFF(false),
    m_recvXOFF(false),
    m_callbackArgs(nullptr),
    m_rxReadyCallback(nullptr),
    m_rxCallback(nullptr),
    m_lineStatusCallback(nullptr),
    m_parityError(false),
    m_framingError(false),
    m_overflowError(false),
    m_breakDetected(false)
{
  m_rxPin = m_txPin = m_rtsPin = m_ctsPin = m_dtrPin = m_dsrPin = m_dcdPin = m_riPin = GPIO_UNUSED;
  m_idx = 0;
  m_dev = nullptr;
  m_inverted = false;
  s_rxISR = &SerialPort::uart_isr;   // private: its address can be taken only inside the class
}


void SerialPort::setCallbacks(void * args, RXReadyCallback rxReadyCallback, RXCallback rxCallback, LineStatusCallback lineStatusCallback)
{
  m_callbackArgs       = args;
  m_rxReadyCallback    = rxReadyCallback;
  m_rxCallback         = rxCallback;
  m_lineStatusCallback = lineStatusCallback;
}


int SerialPort::uartGetRXFIFOCount()
{
  auto it = s_links.find(this);
  if (it == s_links.end() || !it->second.rx)
    return 0;
  std::lock_guard<std::mutex> lock(it->second.rx->mutex);
  return std::min<int>(it->second.rx->pending.size(), 127);
}


void SerialPort::uartFlushTXFIFO()
{
}


void SerialPort::uartFlushRXFIFO()
{
  auto it = s_links.find(this);
  if (it != s_links.end() && it->second.rx) {
    std::lock_guard<std::mutex> lock(it->second.rx->mutex);
    it->second.rx->pending.clear();
  }
}


void SerialPort::setRTSStatus(bool value)
{
  m_RTSStatus = value;
}


void SerialPort::setDTRStatus(bool value)
{
  m_DTRStatus = value;
}


void SerialPort::setSignals(int rxPin, int txPin, int rtsPin, int ctsPin, int dtrPin, int dsrPin, int dcdPin, int riPin)
{
  m_rxPin  = int2gpio(rxPin);
  m_txPin  = int2gpio(txPin);
  m_rtsPin = int2gpio(rtsPin);
  m_ctsPin = int2gpio(ctsPin);
  m_dtrPin = int2gpio(dtrPin);
  m_dsrPin = int2gpio(dsrPin);
  m_dcdPin = int2gpio(dcdPin);
  m_riPin  = int2gpio(riPin);
}


void SerialPort::setup(int uartIndex, uint32_t baud, int dataLength, char parity, float stopBits, FlowControl flowControl, bool inverted)
{
  m_idx         = uartIndex;
  m_flowControl = flowControl;
  m_inverted    = inverted;

  if (!m_initialized) {
    PortLink link;
    bool console = uartIndex == 0 || m_rxPin == GPIO_NUM_3 || m_txPin == GPIO_NUM_1 || emu_config().serialMode == "console";
    if (!console)
      link.endpoint = startShell(&link.rx, &link.shellPID);
    if (!link.endpoint) {
      startConsole();
      link.endpoint = &s_console;
      link.rx       = &s_consoleRx;
    }
    s_links[this] = link;
    std::lock_guard<std::mutex> lock(link.rx->mutex);
    link.rx->port = this;
  }

  m_sentXOFF = false;
  m_recvXOFF = false;
  m_initialized = true;

  deliverToPort(s_links[this].rx);
}


void SerialPort::setBaud(int value)
{
}


void SerialPort::setFrame(int dataLength, char parity, float stopBits)
{
}


void SerialPort::flowControl(bool enableRX)
{
  if (enableRX) {
    if (m_sentXOFF) {
      m_sentXOFF = false;
      auto it = s_links.find(this);
      if (it != s_links.end())
        deliverToPort(it->second.rx);
    }
  } else
    m_sentXOFF = true;
}


bool SerialPort::readyToSend()
{
  if ((m_flowControl == FlowControl::Software || m_flowControl == FlowControl::Hardsoft) && m_recvXOFF)
    return false;
  return true;
}


void SerialPort::send(uint8_t value)
{
  auto it = s_links.find(this);
  if (it != s_links.end())
    it->second.endpoint->write(&value, 1);
}


void SerialPort::sendBreak(bool value)
{
}


// runs in "ISR context": moves the received bytes to the consumer while it has room
void IRAM_ATTR SerialPort::uart_isr(void * arg)
{
  auto d    = (Delivery *) arg;
  auto ser  = d->port;
  auto rx   = d->rx;
  while (true) {
    if (ser->m_sentXOFF)
      break;
    if (ser->m_rxReadyCallback && !ser->m_rxReadyCallback(ser->m_callbackArgs, true)) {
      ser->m_sentXOFF = true;   // resumed by flowControl(true)
      break;
    }
    uint8_t r;
    {
      std::lock_guard<std::mutex> lock(rx->mutex);
      if (rx->pending.empty())
        break;
      r = rx->pending.front();
      rx->pending.pop_front();
    }
    if ((r == ASCII_XOFF || r == ASCII_XON) && (ser->m_flowControl == FlowControl::Software || ser->m_flowControl == FlowControl::Hardsoft))
      ser->m_recvXOFF = (r == ASCII_XOFF);
    else if (ser->m_rxCallback)
      ser->m_rxCallback(ser->m_callbackArgs, r, true);
  }
}


} // namespace fabgl


namespace {

void deliverToPort(Receiver * rx)
{
  if (!rx)
    return;
  fabgl::SerialPort * port;
  {
    std::lock_guard<std::mutex> lock(rx->mutex);
    port = rx->port;
  }
  if (!port || !port->initialized())
    return;
  Delivery d { port, rx };
  emu_runISR(s_rxISR, &d, 0);
}

} // anonymous namespace


///////////////////////////////////////////////////////////////////////////////////////////////////
// SerialPortTerminalConnector (same as comdrivers/serialport.cpp)

namespace fabgl {


SerialPortTerminalConnector::SerialPortTerminalConnector()
  : m_terminal(nullptr),
    m_serialPort(nullptr),
    m_serialPortRXEnabled(true)
{
}


SerialPortTerminalConnector::SerialPortTerminalConnector(SerialPort * serialPort, Terminal * terminal)
  : SerialPortTerminalConnector()
{
  connect(serialPort, terminal);
}


void SerialPortTerminalConnector::connect(SerialPort * serialPort, Terminal * terminal)
{
  m_serialPort = serialPort;
  m_serialPort->setCallbacks(this, rxReadyCallback, rxCallback);

  m_terminal = terminal;
  m_terminal->connectKeyboard();

  m_terminal->onReceive = [&](uint8_t c) {
    // resume RX?
    if (!m_serialPort->readyToReceive() && m_terminal->availableForWrite())
      m_serialPort->flowControl(true);
  };

  m_terminal->onReadyToSend = [&](bool * readyToSend) {
    // suspend/resume TX?
    if (*readyToSend)
      *readyToSend = m_serialPort->readyToSend();
  };

  m_terminal->onSend = [&](uint8_t c) {
    m_serialPort->send(c);
  };
}


void SerialPortTerminalConnector::rxCallback(void * args, uint8_t value, bool fromISR)
{
  auto obj = (SerialPortTerminalConnector *) args;
  if (obj->m_serialPortRXEnabled)
    obj->m_terminal->write(value, fromISR);
}


bool SerialPortTerminalConnector::rxReadyCallback(void * args, bool fromISR)
{
  auto obj = (SerialPortTerminalConnector *) args;
  return obj->m_terminal->availableForWrite(fromISR) > 0;
}


} // namespace fabgl
