#! /usr/bin/env python
# -*- coding: utf-8 -*-

# Copyright (c) 2024 Realtek Semiconductor Corp.
# SPDX-License-Identifier: Apache-2.0

import socket
import json
import threading
import time
import base64
from typing import Optional, Dict, Any
from serial.serialutil import SerialException, SerialTimeoutException
from version_manager import *


class RemoteSerial:
    def __init__(self, logger, remote_server: str, remote_port: int, port: str, baudrate: int = 9600, source: str = "unknown"):
        """
        Initialize remote serial proxy
        :param logger: logger object (external input, for unified log format)
        :param remote_server: remote serial server IP
        :param remote_port: remote serial server port
        :param port: remote serial port name (e.g. "COM3", "/dev/ttyUSB0")
        :param baudrate: serial baud rate
        :param source: caller identity, "flash" or "monitor"
        """
        self.logger = logger
        self.remote_server = remote_server
        self.remote_port = remote_port
        self.port = port
        self.baudrate = baudrate
        self.source = source
        # USB vendor ID reported by the server on open (None: not a USB port); stays
        # unknown with an old server that does not report it
        self.vid_known = False
        self.vid: Optional[int] = None

        # Core state variables
        self.tcp_socket: Optional[socket.socket] = None
        self.receive_buffer = bytearray()  # Binary receive buffer, guarded by rx_cond
        # Filled by the receive thread and drained by the caller thread: the lock keeps bytes from being lost
        # between the two, and the notify wakes read_wait() at once instead of a sleep polling
        self.rx_cond = threading.Condition()
        # Optional server features reported by query_version, e.g. "write_queue" (queue_write/queue_reset)
        self.features = []
        # Set by a serial_data the server sent when it stopped its write queue, guarded by rx_cond
        self.queue_stopped = False
        self.receive_thread: Optional[threading.Thread] = None
        self.is_open = False  # Whether serial is open (TCP connected + serial command succeeds)
        self.response_event = threading.Event()  # Command response synchronization event
        self.last_response: Dict[str, Any] = {}  # Last command response

        # Initialize logger
        self.logger.debug(
            f"[RemoteSerial][{self.port}] Initialize remote serial proxy - "
            f"Server: {self.remote_server}:{self.remote_port}, baudrate: {self.baudrate}"
        )
        # 1. Establish TCP connection (just connect, not start the receive thread)
        self._connect_tcp()
        self.receive_thread = threading.Thread(
            target=self._receive_loop,
            daemon=True,
            name=f"RemoteSerialRecv-{self.port}"
        )
        self.receive_thread.start()
        self.logger.debug(f"[RemoteSerial][{self.port}] Receive thread started: {self.receive_thread.name}")

    def _connect_tcp(self) -> bool:
        """
        Establish TCP connection with remote serial server
        :return: Returns True if connected successfully, raises SerialException on failure
        """
        self.logger.debug(f"[RemoteSerial][{self.port}] Trying TCP connection: {self.remote_server}:{self.remote_port}")
        try:
            self.tcp_socket = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            # self.tcp_socket.settimeout(10)  # TCP connect timeout 10s
            self.tcp_socket.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            self.logger.debug(f"[RemoteSerial][{self.port}] TCP_NODELAY set")
            self.tcp_socket.connect((self.remote_server, self.remote_port))
            self.logger.debug(f"[RemoteSerial][{self.port}] TCP connection succeeded")
            return True
        except socket.timeout:
            raise SerialException(f"[RemoteSerial][{self.port}] TCP connection timed out (10s)- {self.remote_server}:{self.remote_port}")
        except ConnectionRefusedError:
            raise SerialException(f"[RemoteSerial][{self.port}] TCP connection refused - server not started or wrong port")
        except Exception as e:
            raise SerialException(f"[RemoteSerial][{self.port}] TCP connection failed: {str(e)}")

    def _receive_loop(self):
        """
        Core logic of receive thread: continuously read TCP data, parse into buffer or trigger response
        """
        self.logger.debug(f"[RemoteSerial][{self.port}] Receive thread running")
        buffer = ""
        while self.tcp_socket:
            try:
                # Read TCP data (as text, as server sends JSON+newline-delimited)
                data = self.tcp_socket.recv(4096).decode('utf-8', errors='strict')
                if not data:
                    self.logger.error(f"[RemoteSerial][{self.port}] Server closed connection, recv returned empty data")
                    raise ConnectionAbortedError("Server closed connection")

                buffer += data

                # Split by newline for complete messages (handle sticky packets)
                while '\n' in buffer:
                    msg_str, buffer = buffer.split('\n', 1)
                    msg_str = msg_str.strip()
                    if not msg_str:
                        continue
                    self._parse_message(msg_str)
            except ConnectionResetError as e:
                self.logger.error(f"[RemoteSerial][{self.port}] Connection reset: {str(e)}")
                break
            except ConnectionAbortedError as e:
                self.logger.error(f"[RemoteSerial][{self.port}] Receive thread exception: {str(e)}")
                break
            except Exception as e:
                self.logger.error(f"[RemoteSerial][{self.port}] Receive thread exception: {str(e)}", exc_info=True)
                break

        self.is_open = False
        with self.rx_cond:
            self.rx_cond.notify_all()
        if self.tcp_socket:
            self.tcp_socket.close()
        self.logger.info(f"[RemoteSerial][{self.port}] Receive thread exited")

    def _parse_message(self, msg_str: str):
        """
        Parse JSON message from server
        :param msg_str: Complete JSON string (without newline)
        """
        try:
            msg = json.loads(msg_str)
            msg_type = msg.get("type")

            if msg_type == "command_response":
                self.last_response = msg
                self.logger.debug(
                    f"[RemoteSerial][{self.port}] Received command response - "
                    f"Success: {msg.get('success')}, message: {msg.get('message', '无')}"
                )
                self.response_event.set()

            elif msg_type == "serial_data":
                if msg.get("port") != self.port:
                    self.logger.warning(f"[RemoteSerial][{self.port}] Received data from other port (ignored): {msg.get('port')}")
                    return

                base64_data = msg.get("data", "")
                if not base64_data:
                    self.logger.warning(f"[RemoteSerial][{self.port}] Serial data empty (Base64)")
                    return

                try:
                    raw_data = base64.b64decode(base64_data, validate=True)
                    with self.rx_cond:
                        self.receive_buffer += raw_data
                        if msg.get("queue_stopped"):
                            self.queue_stopped = True
                        self.rx_cond.notify_all()
                except base64.binascii.Error as e:
                    self.logger.error(f"[RemoteSerial][{self.port}] Base64 decode failed: {str(e)}, data: {base64_data[:100]}...")

            elif msg_type == "report_version":
                self.last_response = msg
                self.logger.debug(
                    f"[RemoteSerial][{self.port}] Received command response - "
                    f"Success: {msg.get('success')}, message: {msg.get('message', '无')}"
                )
                self.response_event.set()
            elif msg_type == "port_preempted":
                self.logger.warning(
                    f"[RemoteSerial][{self.port}] Port preempted by flash, stopping."
                )
                self.is_open = False
            else:
                self.logger.warning(f"[RemoteSerial][{self.port}] Unknown message type: {msg_type}, message: {msg_str[:200]}...")

        except json.JSONDecodeError as e:
            self.logger.error(f"[RemoteSerial][{self.port}] JSON parse failed: {str(e)}, raw: {msg_str[:200]}...")

    def _send_command(self, cmd: Dict[str, Any], timeout: float = 5.0) -> Dict[str, Any]:
        """
        Send command to remote server and wait for response
        :param cmd: command dict (will be converted to JSON)
        :param timeout: response timeout (seconds)
        :return: server response dict
        """
        if not self.is_open or not self.tcp_socket:
            raise SerialException(f"[RemoteSerial][{self.port}] Send command failed: serial not open")

        self.response_event.clear()
        self.last_response = {}
        cmd_str = json.dumps(cmd) + "\n"

        try:
            self.logger.debug(f"[RemoteSerial][{self.port}] Sending command (timeout {timeout}s): {cmd_str.strip()[:300]}...")
            self.tcp_socket.sendall(cmd_str.encode('utf-8'))

            # Wait for response or timeout
            if self.response_event.wait(timeout):
                return self.last_response
            else:
                raise SerialTimeoutException(
                    f"[RemoteSerial][{self.port}] Command response timeout ({timeout}s) - Command: {cmd.get('type')}"
                )
        except Exception as e:
            raise SerialException(f"[RemoteSerial][{self.port}] Send command exception: {str(e)}")

    def validate(self, password):
        try:
            validate_cmd = {
                "type": "validate",
                "password": password
            }
            self.is_open = True
            resp = self._send_command(validate_cmd, timeout=10.0)

            if not resp.get("success", False):
                self.logger.debug(f"[RemoteSerial][{self.port}] Validate failed")
                raise SerialException(f"[RemoteSerial][{self.port}] Remote serial validate failed: Wrong password")
            self.is_open = False
            self.logger.debug(f"[RemoteSerial][{self.port}] Remote serial port validate successfully")
        except Exception as e:
            self.close()
            raise SerialException(f"[RemoteSerial][{self.port}] Validate serial failed: {str(e)}")

    def query_version(self):
        try:
            query_version_cmd = {
                "type": "query_version"
            }
            self.is_open = True
            resp = self._send_command(query_version_cmd, timeout=10.0)
            if not resp.get("version", None):
                self.logger.debug(f"[RemoteSerial][{self.port}] query version not supported")
                raise SerialException(f"[RemoteSerial][{self.port}] Remote serial query version not supported: Please update the latest from: {latest_url}")
            else:
                report_version = resp.get("version")
                self.features = resp.get("features") or []
                self.logger.debug(f"[RemoteSerial][{self.port}] query version: {report_version}, features: {self.features}")
                if not isVersionLatest(report_version, min_compatible_version):
                    self.logger.debug(f"[RemoteSerial][{self.port}] query version not matched")
                    raise SerialException(f"[RemoteSerial][{self.port}] Remote serial query version[{report_version}] older than minimum version[{min_compatible_version}]:  Please update the latest[{version}] from: {latest_url}")
            self.is_open = False
        except Exception as e:
            self.close()
            raise SerialException(f"{str(e)}")

    def open(self):
        if self.is_open:
            self.logger.debug(f"[RemoteSerial][{self.port}] Serial already opened, skip")
            return
        self.logger.debug(f"[RemoteSerial][{self.port}] Trying to open serial")
        try:
            self.is_open = True
            open_cmd = {
                "type": "open_port",
                "port": self.port,
                "source": self.source,
                "options": {
                    "baudRate": self.baudrate,
                    "dataBits": 8,
                    "stopBits": 1,
                    "parity": "none",
                    "timeout": 0.1
                }
            }
            resp = self._send_command(open_cmd, timeout=10.0)

            if not resp.get("success", False):
                self.logger.debug(f"[RemoteSerial][{self.port}] Open failed")
                self.is_open = False
                err_msg = resp.get("message", "Unknown error")
                raise SerialException(f"[RemoteSerial][{self.port}] Remote serial open failed: {err_msg}")

            # set is_open and start receive thread
            self.is_open = True
            self.vid_known = "vid" in resp
            self.vid = resp.get("vid")

            self.logger.debug(f"[RemoteSerial][{self.port}] Remote serial port opened successfully (baudrate: {self.baudrate})")
        except Exception as e:
            self.close()
            raise SerialException(f"[RemoteSerial][{self.port}] Open serial failed: {str(e)}")

    def close(self, close_tcp: bool = False):
        """
        Close remote serial: send close_port command + optionally close TCP

        :param close_tcp: If True, also close the TCP socket connection.
                          Default is False to support multiple open/close on same connection.
                          MCP layer should pass True when disconnecting.
        """
        self.logger.debug(f"[RemoteSerial][{self.port}] Start closing remote serial")

        # 1. Mark state as closed (end receive thread loop)
        if not self.is_open:
            self.logger.debug(f"[RemoteSerial][{self.port}] Serial already closed, skip")
            return
        # 2. Send close serial command (try even if TCP error)
        try:
            if self.tcp_socket:
                close_cmd = {"type": "close_port", "port": self.port}
                resp = self._send_command(close_cmd, timeout=3.0)
                if resp.get("success", False):
                    self.logger.debug(f"[RemoteSerial][{self.port}] Remote serial close command succeeded")
                else:
                    self.logger.warning(f"[RemoteSerial][{self.port}] Remote serial close command failed: {resp.get('message', 'No response')}")
        except Exception as e:
            self.logger.error(f"[RemoteSerial][{self.port}] Send close command exception: {str(e)}")

        self.is_open = False
        with self.rx_cond:
            self.receive_buffer.clear()
            self.rx_cond.notify_all()

        # Close TCP socket if requested
        if close_tcp and self.tcp_socket:
            self.tcp_socket.shutdown(socket.SHUT_WR)
            self.tcp_socket.close()
            self.tcp_socket = None
            self.logger.debug(f"[RemoteSerial][{self.port}] TCP socket closed")

    def write(self, data: bytes):
        """
        Write binary data to remote serial (Base64 encode first)
        :param data: binary data to send
        """
        if not self.is_open:
            raise SerialException(f"[RemoteSerial][{self.port}] Write failed: serial not open")
        if not data:
            self.logger.debug(f"[RemoteSerial][{self.port}] Write empty data (ignored)")
            return

        try:
            base64_data = base64.b64encode(data).decode('utf-8')
            write_cmd = {
                "type": "write_data",
                "port": self.port,
                "data": base64_data
            }

            self.logger.debug(
                f"[RemoteSerial][{self.port}] Write data - "
                f"Raw length: {len(data)}B, Base64 length: {len(base64_data)}B"
            )
            resp = self._send_command(write_cmd, timeout=10.0)

            if not resp.get("success", False):
                raise SerialException(f"[RemoteSerial][{self.port}] Write data failed: {resp.get('message', 'Unknown error')}")
            self.logger.debug(f"[RemoteSerial][{self.port}] Write data succeeded")
        except Exception as e:
            raise SerialException(f"[RemoteSerial][{self.port}] Write exception: {str(e)}")

    @property
    def supports_write_queue(self) -> bool:
        return "write_queue" in self.features

    @property
    def supports_write_queue_ack(self) -> bool:
        """The server takes the ACK byte of a queued frame from queue_write, see queue_write(ack)"""
        return "write_queue_ack" in self.features

    def queue_write(self, data: bytes, ack: Optional[int] = None):
        """
        Queue a frame on the server without waiting for any reply: the server writes it once the frame
        before is answered with its ACK byte, so the ACK does not need a round trip to this client before the
        next frame goes out. A frame answered otherwise stops the queue, see queue_read_response()
        :param ack: ACK byte of this frame, the floader ACK (0xB0) if None. Needs supports_write_queue_ack.
        """
        if not self.is_open:
            raise SerialException(f"[RemoteSerial][{self.port}] Queue write failed: serial not open")
        cmd = {"type": "queue_write", "port": self.port, "data": base64.b64encode(data).decode('utf-8')}
        if ack is not None:
            cmd["ack"] = ack
        self.tcp_socket.sendall((json.dumps(cmd) + "\n").encode('utf-8'))

    def queue_read_response(self, timeout: float):
        """
        Wait for the response byte of the oldest queued frame
        :return: (byte, stopped): byte is None if none came in timeout, or if the server stopped its queue
                 (then the frames queued after the last response were dropped and must be resent)
        """
        deadline = time.monotonic() + timeout
        with self.rx_cond:
            while self.is_open and not self.receive_buffer and not self.queue_stopped:
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    break
                self.rx_cond.wait(remaining)
            if not self.is_open:
                raise SerialException(f"[RemoteSerial][{self.port}] Read failed: serial not open")
            if self.receive_buffer:
                byte = self.receive_buffer[0]
                del self.receive_buffer[:1]
                return byte, self.queue_stopped
            return None, self.queue_stopped

    def queue_reset(self):
        """Drop the frames queued on the server and restart its write queue"""
        resp = self._send_command({"type": "queue_reset", "port": self.port}, timeout=5.0)
        with self.rx_cond:
            self.queue_stopped = False
        if not resp.get("success", False):
            raise SerialException(f"[RemoteSerial][{self.port}] Queue reset failed: {resp.get('message', 'Unknown error')}")

    def read(self, size: int = 1) -> bytes:
        """
        Read specified length of binary data from receive buffer
        :param size: length to read (bytes)
        :return: binary data read (returns actual length if less than size)
        """
        if not self.is_open:
            raise SerialException(f"[RemoteSerial][{self.port}] Read failed: serial not open")

        # Get data from buffer
        with self.rx_cond:
            read_data = bytes(self.receive_buffer[:size])
            del self.receive_buffer[:size]
            left = len(self.receive_buffer)
        self.logger.debug(
            f"[RemoteSerial][{self.port}] Read data - "
            f"Requested: {size}B, Read: {len(read_data)}B, Buffer left: {left}B"
        )
        return read_data

    def read_wait(self, size: int, timeout: float) -> bytes:
        """
        Wait until size bytes are received or timeout, then read like read(): woken by the receive thread
        as soon as data comes, unlike a read() polling with sleep (about 1.6ms or even 15ms per sleep on Windows)
        :param size: length to read (bytes)
        :param timeout: max wait time (seconds); on Windows a wait without data may last up to ~16ms longer
        :return: binary data read (less than size on timeout)
        """
        deadline = time.monotonic() + timeout
        with self.rx_cond:
            while self.is_open and len(self.receive_buffer) < size:
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    break
                self.rx_cond.wait(remaining)
            if not self.is_open:
                raise SerialException(f"[RemoteSerial][{self.port}] Read failed: serial not open")
            read_data = bytes(self.receive_buffer[:size])
            del self.receive_buffer[:size]
        return read_data

    def inWaiting(self) -> int:
        """
        Return number of bytes waiting in receive buffer
        :return: buffer length
        """
        if not self.is_open:
            raise SerialException(f"[RemoteSerial][{self.port}] Read failed: serial not open")
        with self.rx_cond:
            return len(self.receive_buffer)

    def flushInput(self):
        """
        Clear receive buffer (local only, no server interaction)
        """
        with self.rx_cond:
            old_len = len(self.receive_buffer)
            self.receive_buffer.clear()
        self.logger.debug(f"[RemoteSerial][{self.port}] Cleared receive buffer - old length: {old_len}B")

    def flushOutput(self):
        """
        Flush output buffer (no local output buffer for remote serial, just for serial.Serial API compatibility)
        """
        self.logger.debug(f"[RemoteSerial][{self.port}] flushOutput: No action required for remote serial (no local output buffer)")

    # ------------------------------
    # Simulate serial.Serial's DTR/RTS properties
    # ------------------------------
    @property
    def dtr(self):
        self.logger.debug(f"[RemoteSerial][{self.port}] Get DTR: not supported, return False")
        return False

    @dtr.setter
    def dtr(self, value):
        self.logger.debug(f"[RemoteSerial][{self.port}] Set DTR: not supported, ignored value={value}")

    @property
    def rts(self):
        self.logger.debug(f"[RemoteSerial][{self.port}] Get RTS: not supported, return False")
        return False

    @rts.setter
    def rts(self, value):
        self.logger.debug(f"[RemoteSerial][{self.port}] Set RTS: not supported, ignored value={value}")

    def control_dtr_rts(self, timing: list, action_name: str = "control_dtr_rts", timeout: float = 10.0) -> bool:
        """
        Send control_dtr_rts command to execute DTR/RTS timing sequence on server.

        This is a generic API for controlling DTR/RTS signals with custom timing sequences.

        :param timing: List of timing steps. Each step is a dict with one of:
                       - {"dtr": 0|1} - Set DTR signal
                       - {"rts": 0|1} - Set RTS signal
                       - {"delay": ms} - Delay in milliseconds
        :param action_name: Description for logging (e.g., "enter_download_mode", "reset_device")
        :param timeout: Response timeout (seconds)
        :return: True if successful, raises exception otherwise
        """
        if not self.tcp_socket:
            raise SerialException(f"[RemoteSerial][{self.port}] control_dtr_rts failed: TCP not connected")

        try:
            cmd = {
                "type": "control_dtr_rts",
                "port": self.port,
                "timing": timing,
                "action_name": action_name
            }

            self.logger.debug(f"[RemoteSerial][{self.port}] Sending control_dtr_rts command: {action_name}")
            was_open = self.is_open
            self.is_open = True
            try:
                resp = self._send_command(cmd, timeout=timeout)
            finally:
                self.is_open = was_open

            if not resp.get("success", False):
                raise SerialException(
                    f"[RemoteSerial][{self.port}] control_dtr_rts failed: {resp.get('message', 'Unknown error')}"
                )
            self.logger.debug(f"[RemoteSerial][{self.port}] control_dtr_rts succeeded: {action_name}")
            return True
        except SerialException:
            raise
        except Exception as e:
            raise SerialException(f"[RemoteSerial][{self.port}] control_dtr_rts exception: {str(e)}")

    def enter_download_mode(self, timing: list = None, timeout: float = 10.0) -> bool:
        """
        Send enter_download_mode command to trigger DTR/RTS sequence on server.
        Uses default timing from Reburn.cfg if not specified.
        """
        if timing is None:
            timing = [
                {"dtr": 0}, {"rts": 1}, {"delay": 200},
                {"dtr": 1}, {"rts": 0}, {"delay": 100},
                {"dtr": 0}
            ]
        return self.control_dtr_rts(timing, "enter_download_mode", timeout)

    def set_baudrate(self, baudrate: int, timeout: float = 5.0) -> bool:
        """
        Set baudrate without closing the serial port (preserves DTR/RTS states)
        :param baudrate: New baudrate to set
        :param timeout: Response timeout (seconds)
        :return: True if successful, raises exception otherwise
        """
        if not self.tcp_socket:
            raise SerialException(f"[RemoteSerial][{self.port}] Set baudrate failed: TCP not connected")

        try:
            baudrate_cmd = {
                "type": "baudrate",
                "port": self.port,
                "baud": baudrate
            }

            old_baudrate = self.baudrate
            self.logger.debug(f"[RemoteSerial][{self.port}] Setting baudrate: {old_baudrate} -> {baudrate}")

            # Temporarily set is_open for _send_command check
            was_open = self.is_open
            self.is_open = True
            try:
                resp = self._send_command(baudrate_cmd, timeout=timeout)
            finally:
                self.is_open = was_open

            if not resp.get("success", False):
                raise SerialException(
                    f"[RemoteSerial][{self.port}] Set baudrate failed: {resp.get('message', 'Unknown error')}"
                )

            # Update local baudrate attribute
            self.baudrate = baudrate
            self.logger.debug(f"[RemoteSerial][{self.port}] Set baudrate succeeded")
            return True
        except SerialException:
            raise
        except Exception as e:
            raise SerialException(f"[RemoteSerial][{self.port}] Set baudrate exception: {str(e)}")

    def reset_device(self, timing: list = None, timeout: float = 10.0) -> bool:
        """
        Send reset_device command to trigger DTR/RTS reset sequence on server.
        Uses default timing from Reset.cfg if not specified.
        """
        if timing is None:
            timing = [
                {"dtr": 0}, {"rts": 1}, {"delay": 200},
                {"rts": 0}, {"dtr": 0}
            ]
        return self.control_dtr_rts(timing, "reset_device", timeout)

    # ------------------------------
    # Context manager support (with statement)
    # ------------------------------
    def __enter__(self):
        self.open()
        return self

    def __exit__(self, exc_type, exc_val, exc_tb):
        self.close()
        self.logger.info(f"[RemoteSerial][{self.port}] __exit__ close")
        if exc_type:
            self.logger.error(f"[RemoteSerial][{self.port}] Context manager exception: {exc_type.__name__}: {exc_val}")

    def __del__(self):
        """Destructor: make sure to close resource"""
        if self.is_open:
            self.logger.debug(f"[RemoteSerial][{self.port}] Destructor: closing unreleased remote serial")
            self.close()
