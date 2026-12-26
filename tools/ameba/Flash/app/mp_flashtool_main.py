import html
import os
import sys
import time

from version_info import gui_version
from copy import deepcopy

from PySide6.QtCore import Qt, QTimer
from PySide6.QtGui import QFont, QGuiApplication, QIcon
from PySide6.QtWidgets import (
    QCheckBox, QComboBox, QFileDialog, QFrame, QGridLayout,
    QGroupBox, QHBoxLayout, QHeaderView, QLabel, QLineEdit, QMainWindow,
    QMenu, QMessageBox, QScrollArea, QSpinBox, QStatusBar,
    QTableWidget, QTableWidgetItem, QTabWidget, QVBoxLayout, QWidget, QPushButton,
)

from base.json_utils import JsonUtils
from base.device_profile import RtkDeviceProfile
from base.memory_info import MemoryInfo
from base.version import Version
from base.rt_settings import RtSettings
from app.port_progress_widget import PortProgressWidget
from app.download_worker import DownloadWorker
from app.detect_layout_worker import DetectLayoutWorker
from app.jig_monitor import JigSession

# Oldest device profile version supported, profiles older than 1.2.0 are converted on load
MinSupportedDeviceProfileVersion = (1, 1, 0)


class MPFlashToolMain(QMainWindow):

    # Startup-height model (see _compute_window_height):
    #   height = LIST_CHROME_HEIGHT + visible_ports * PORT_ROW_STRIDE
    PORT_ROW_STRIDE = 22       # px per port row (row height + inter-row spacing)
    LIST_CHROME_HEIGHT = 320   # px for tabs/config/header/buttons/status bar/margins
    DEFAULT_VISIBLE_PORTS = 20
    MIN_WINDOW_HEIGHT = 540    # floor: keep a normal-looking GUI for small port counts

    def __init__(self):
        super().__init__()

        self.tool_title = "Ameba MP Flash Tool"
        self.tool_title_cn = "Ameba 量产烧录工具"
        self._device_label = ""

        self.app_version = gui_version
        self.setWindowTitle(f"{self.tool_title} v{self.app_version}")
        # Height is driven by the GuiVisiblePorts setting so the Download tab's
        # port list can show that many rows without a scroll bar.
        self.setGeometry(200, 100, 720, self._compute_window_height())

        basedir = os.path.dirname(os.path.abspath(__file__))
        icon_path = os.path.join(basedir, "icon/mp_flashtool.ico")
        if os.path.exists(icon_path):
            self.setWindowIcon(QIcon(icon_path))

        self.create_menu_bar()

        main_widget = QWidget()
        self.setCentralWidget(main_widget)
        self.setup_main_content(main_widget)

        self.status_bar = QStatusBar()
        image_path = self.image_line_edit.text().strip()
        if image_path:
            self.status_bar.showMessage(image_path)
        else:
            self.status_bar.showMessage("No image selected")
        self._session_total = 0
        self._session_success = 0
        # The running batch verifies the flash instead of downloading: not counted in the
        # download statistics
        self._verify_session = False
        # Result of a verify: "Verify PASS" or "Verify FAIL", the SHA-256 of the image files and of
        # the devices in its tooltip. A normal status bar widget, hidden while a temporary message
        # is shown
        self._verify_hashes = {}   # (row, port) -> verify_hash_results
        self._verify_errors = {}   # (row, port) -> message of a failed port
        self._verify_result_label = QLabel()
        self.status_bar.addWidget(self._verify_result_label)
        self._session_statistics_label = QLabel()
        self.status_bar.addPermanentWidget(self._session_statistics_label)
        self._update_session_statistics_label()
        self.setStatusBar(self.status_bar)

        self._saved_ports = None
        self._active_workers = 0
        self._running_workers = set()
        self._active_batch_log_file = None
        # Workers whose current download has not reported a result yet; a worker
        # that exits while listed here is counted as a failure.
        self._workers_pending_result = set()
        self._jig_session = None   # JigSession of the running continuous download
        self._jig_debounce_s = 0.1
        self._detect_layout_worker = None
        self._port_slot_map = {}
        self._port_rows = []       # list of (device_str, QCheckBox, QLabel, PortProgressWidget)
        self.profile_info = None            # currently loaded RtkDeviceProfile
        self.current_profile_path = ""      # path of the loaded .rdev profile
        self._profile_json = None           # raw JSON dict of the loaded profile, for write-back
        self._layout_mandatory_checkboxes = []   # per-row "mandatory" checkboxes of the layout table
        self._layout_full_erase_checkboxes = []  # per-row "full erase" checkboxes of the layout table
        self._total_timer = None   # QTimer for overall download elapsed time
        self._total_start = 0.0
        self._port_timers = {}     # {row_index: QTimer}
        self._port_starts = {}     # {row_index: start_time}
        self._log_file = None
        self._version_logged_file = None
        self.setup_connections()
        self.load_settings()
        self.scan_and_populate_devices(filter_ports=self._saved_ports)
        self._init_log_file()

    def create_menu_bar(self):
        pass

    def setup_main_content(self, parent_widget):
        # Main QTabWidget — Layout + Download + Configuration
        self.main_tab_widget = QTabWidget()

        # ── Layout Tab (device profile & image layout) ────────────────────────
        profile_tab = QWidget()
        self._build_profile_selection_tab(profile_tab)
        self.main_tab_widget.addTab(profile_tab, "Layout")

        # ── Download Tab (flash download settings) ────────────────────────────
        common_tab = QWidget()
        self._build_common_tab(common_tab)
        self.main_tab_widget.addTab(common_tab, "Download")

        # ── Configuration Tab (Post Process) ─────────
        options_tab = QWidget()
        self._build_options_tab(options_tab)
        self.main_tab_widget.addTab(options_tab, "Configuration")

        # Default to Download tab, but disable its content until a profile is loaded.
        self.main_tab_widget.setCurrentIndex(1)
        self._download_container.setEnabled(False)

        parent_layout = QVBoxLayout(parent_widget)
        parent_layout.addWidget(self.main_tab_widget)

    def _build_profile_selection_tab(self, tab_widget):
        """Build the Profile tab — label, line edit, Browse button, and image layout table."""
        layout = QVBoxLayout(tab_widget)
        layout.setContentsMargins(20, 25, 20, 10)
        layout.setSpacing(12)

        self.profile_line_edit = QLineEdit()
        self.profile_line_edit.setPlaceholderText("Select a profile (.rdev)...")
        self.profile_browse_button = QPushButton("Browse")

        row_layout = QHBoxLayout()
        self._lbl_profile = QLabel("Profile:")
        row_layout.addWidget(self._lbl_profile)
        row_layout.addWidget(self.profile_line_edit, 1)
        row_layout.addWidget(self.profile_browse_button)
        layout.addLayout(row_layout)

        layout.addSpacing(10)

        # ── Image Layout Table ─────────────────────────────────────────
        self._lbl_image_layout = QLabel("Layout:")
        layout.addWidget(self._lbl_image_layout)
        self.profile_image_table = QTableWidget()
        self.profile_image_table.setColumnCount(6)
        self.profile_image_table.setHorizontalHeaderLabels(
            ["", "Image Name", "Start Addr (Hex)", "End Addr (Hex)", "Partition Type", "Full Erase"]
        )
        self.profile_image_table.horizontalHeader().setSectionResizeMode(
            0, QHeaderView.ResizeMode.ResizeToContents
        )
        self.profile_image_table.horizontalHeader().setSectionResizeMode(
            1, QHeaderView.ResizeMode.Stretch
        )
        self.profile_image_table.horizontalHeader().setSectionResizeMode(
            2, QHeaderView.ResizeMode.Stretch
        )
        self.profile_image_table.horizontalHeader().setSectionResizeMode(
            3, QHeaderView.ResizeMode.Stretch
        )
        self.profile_image_table.horizontalHeader().setSectionResizeMode(
            4, QHeaderView.ResizeMode.Stretch
        )
        self.profile_image_table.horizontalHeader().setSectionResizeMode(
            5, QHeaderView.ResizeMode.ResizeToContents
        )
        self.profile_image_table.verticalHeader().setVisible(False)
        self.profile_image_table.verticalHeader().setDefaultSectionSize(28)
        # The Layout table is editable: users may tweak Image Name / Address /
        # Partition Type and toggle the Mandatory / Full Erase checkboxes. The edits
        # are synced back into self.profile_info before flashing (so the run uses
        # them) and written back to the profile file on close. Factory Mode locks
        # editing (see _apply_factory_mode).
        self.profile_image_table.setEditTriggers(
            QTableWidget.EditTrigger.DoubleClicked
            | QTableWidget.EditTrigger.EditKeyPressed
            | QTableWidget.EditTrigger.AnyKeyPressed
        )
        self.profile_image_table.horizontalHeader().setStretchLastSection(False)
        layout.addWidget(self.profile_image_table, 1)

        layout.addStretch()

    def _build_common_tab(self, tab_widget):
        """Build the Download tab — config grid on left, checkboxes on right."""
        self._download_container = QGroupBox()
        self._download_container.setTitle("")
        main_layout = QVBoxLayout(self._download_container)
        main_layout.setContentsMargins(0, 0, 0, 0)

        top_section_layout = QHBoxLayout()
        top_section_layout.addLayout(self.create_config_layout(), 2)
        top_section_layout.addWidget(self.create_download_options_widget(), 1, Qt.AlignmentFlag.AlignTop)
        main_layout.addLayout(top_section_layout)
        main_layout.addSpacing(25)

        main_layout.addLayout(self.create_device_list_layout())

        # Bottom buttons
        bottom_layout = QHBoxLayout()
        self.scan_button = QPushButton("Scan Devices")
        self.detect_layout_button = QPushButton("Detect Layout")
        self.detect_layout_button.setVisible(False)
        self.download_button = QPushButton("Download")
        # Verify the images in flash with the SHA-256 calculated by the flashloader, no download
        self.verify_button = QPushButton("Verify")

        # One equal width column per button, the button centered in it: Scan | (Reorder Port
        # Mapping) | Download | Verify. The Reorder Port Mapping column is hidden with its button
        # outside the reorder mode, so that the visible buttons stay evenly spread.
        def button_column(button):
            column = QWidget()
            column_layout = QHBoxLayout(column)
            column_layout.setContentsMargins(0, 0, 0, 0)
            column_layout.addStretch()
            column_layout.addWidget(button)
            column_layout.addStretch()
            return column

        self._detect_layout_column = button_column(self.detect_layout_button)
        self._detect_layout_column.setVisible(False)
        for column in (button_column(self.scan_button), self._detect_layout_column,
                       button_column(self.download_button), button_column(self.verify_button)):
            bottom_layout.addWidget(column, 1)
        main_layout.addLayout(bottom_layout)

        tab_layout = QVBoxLayout(tab_widget)
        tab_layout.addWidget(self._download_container)

    def create_config_layout(self):
        v_layout = QVBoxLayout()
        grid = QGridLayout()
        grid.setContentsMargins(0, 5, 0, 0)
        grid.setSpacing(8)

        baud_rates = [
            "115200", "128000", "153600", "230400", "380400",
            "460800", "500000", "921600", "1000000", "1382400",
            "1444400", "1500000", "2000000", "3000000",
        ]
        self.baudrate_combo = QComboBox()
        self.baudrate_combo.addItems(baud_rates)
        self.baudrate_combo.setCurrentText("1500000")
        self.baudrate_combo.setMaxVisibleItems(len(baud_rates))

        self._lbl_baudrate = QLabel("Baudrate:")
        grid.addWidget(self._lbl_baudrate, 0, 0, Qt.AlignmentFlag.AlignLeft)
        grid.addWidget(self.baudrate_combo, 0, 1)

        self.image_line_edit = QLineEdit()
        self.browse_button = QPushButton("Browse")
        self._lbl_image_dir = QLabel("Image/Dir:")
        grid.addWidget(self._lbl_image_dir, 1, 0, Qt.AlignmentFlag.AlignLeft)
        grid.addWidget(self.image_line_edit, 1, 1)
        grid.addWidget(self.browse_button, 1, 2)

        self.addr_hex_edit = QLineEdit("0x08000000")
        self._lbl_addr = QLabel("Addr (Hex):")
        grid.addWidget(self._lbl_addr, 2, 0, Qt.AlignmentFlag.AlignLeft)
        grid.addWidget(self.addr_hex_edit, 2, 1)

        self.len_hex_edit = QLineEdit("0x0")
        self._lbl_len = QLabel("Len (Hex):")
        grid.addWidget(self._lbl_len, 3, 0, Qt.AlignmentFlag.AlignLeft)
        grid.addWidget(self.len_hex_edit, 3, 1)

        v_layout.addLayout(grid)
        return v_layout

    def create_download_options_widget(self):
        """Build the right-side options widget for the Download tab."""
        widget = QWidget()
        layout = QVBoxLayout(widget)
        layout.setContentsMargins(25, 5, 0, 0)
        layout.setSpacing(12)
        self.chip_erase_checkbox = QCheckBox("Chip Erase")
        layout.addWidget(self.chip_erase_checkbox)
        self.usb_download_checkbox = QCheckBox("USB Download")
        layout.addWidget(self.usb_download_checkbox)
        self.verify_checkbox = QCheckBox("Verification")
        self.verify_checkbox.setVisible(False)
        layout.addWidget(self.verify_checkbox)
        layout.addStretch()
        return widget

    def _build_options_tab(self, tab_widget):
        """Build the Options tab — left column with settings, right column with language toggle."""
        tab_layout = QVBoxLayout(tab_widget)
        tab_layout.setContentsMargins(20, 25, 20, 10)
        tab_layout.setSpacing(12)

        top_section = QHBoxLayout()

        # ── Left column: checkboxes + combos ────────────────────────────
        left_layout = QVBoxLayout()
        left_layout.setSpacing(12)

        self.factory_mode_checkbox = QCheckBox("Factory Mode")
        left_layout.addWidget(self.factory_mode_checkbox)

        self.auto_program_spic_addr_mode_4byte_checkbox = QCheckBox("Auto program 4-byte address mode")
        self.auto_program_spic_addr_mode_4byte_checkbox.setChecked(True)
        left_layout.addWidget(self.auto_program_spic_addr_mode_4byte_checkbox)

        self.auto_switch_to_download_mode_with_dtr_rts_checkbox = QCheckBox("Auto enter download mode with DTR/RTS")
        self.auto_switch_to_download_mode_with_dtr_rts_checkbox.setChecked(True)
        left_layout.addWidget(self.auto_switch_to_download_mode_with_dtr_rts_checkbox)

        self.auto_reset_device_with_dtr_rts_checkbox = QCheckBox("Auto reset device with DTR/RTS")
        self.auto_reset_device_with_dtr_rts_checkbox.setChecked(True)
        left_layout.addWidget(self.auto_reset_device_with_dtr_rts_checkbox)

        # Whether a single (merged) image is split by the profile layout so the
        # all-FF padding between/after partitions is skipped. Persisted in the
        # Settings General section and shared with the CLI.
        self.split_single_image_by_layout_checkbox = QCheckBox("Split single image by layout")
        self.split_single_image_by_layout_checkbox.setChecked(False)
        left_layout.addWidget(self.split_single_image_by_layout_checkbox)

        # left_layout.addSpacing(8)

        # ── Save Log + Log Level ───────────────────────────────────────────
        self.save_log_checkbox = QCheckBox("Save Log")
        self.save_log_checkbox.setChecked(True)
        left_layout.addWidget(self.save_log_checkbox)

        self._lbl_log_level = QLabel("Log Level:")
        left_layout.addWidget(self._lbl_log_level)
        self.log_level_combo = QComboBox()
        self._log_level_items = [
            ("Fatal", "fatal"),
            ("Error", "error"),
            ("Warning", "warning"),
            ("Info", "info"),
            ("Debug", "debug"),
        ]
        for text, data in self._log_level_items:
            self.log_level_combo.addItem(text, userData=data)
        self.log_level_combo.setCurrentIndex(
            self.log_level_combo.findData("info")
        )
        self.log_level_combo.setMaximumWidth(280)
        left_layout.addWidget(self.log_level_combo)

        self._lbl_post_process = QLabel("Post Process:")
        left_layout.addWidget(self._lbl_post_process)
        self.post_process_combo = QComboBox()
        self._post_process_items = [
            ("None", "NONE"),
            ("Indicate download result", "INDICATION"),
            ("Reset device", "RESET"),
            ("Boot", "BOOT"),
        ]
        for text, data in self._post_process_items:
            self.post_process_combo.addItem(text, userData=data)
        self.post_process_combo.setCurrentIndex(
            self.post_process_combo.findData("RESET")
        )
        self.post_process_combo.setMaximumWidth(280)
        left_layout.addWidget(self.post_process_combo)

        top_section.addLayout(left_layout)
        top_section.addStretch()

        # ── Right column: language toggle (top-aligned) ─────────────────
        right_layout = QVBoxLayout()
        right_layout.setContentsMargins(40, 0, 0, 0)
        self.lang_checkbox = QCheckBox("中文")
        self.lang_checkbox.setChecked(False)
        right_layout.addWidget(self.lang_checkbox)
        right_layout.addSpacing(12)
        right_layout.addWidget(self._create_continuous_download_group())
        right_layout.addStretch()

        top_section.addLayout(right_layout)

        tab_layout.addLayout(top_section)
        tab_layout.addStretch()

    def _create_continuous_download_group(self):
        """Continuous (JIG) download options: one Download click keeps downloading
        one board per JIG press, detected from CTS; RTS is driven low during the
        start delay and the download so the device boots into download mode."""
        self.continuous_group = QGroupBox("Continuous Download (JIG)")
        grid = QGridLayout(self.continuous_group)
        grid.setSpacing(8)

        self.continuous_download_checkbox = QCheckBox("Enable")
        grid.addWidget(self.continuous_download_checkbox, 0, 0, 1, 2)

        self._lbl_jig_start_delay = QLabel("Start Delay (ms):")
        self.jig_start_delay_spin = QSpinBox()
        self.jig_start_delay_spin.setRange(0, 10000)
        self.jig_start_delay_spin.setSingleStep(50)
        self.jig_start_delay_spin.setValue(500)
        self.jig_start_delay_spin.setToolTip(
            "How long RTS is held low after the JIG is pressed before the download starts."
        )
        grid.addWidget(self._lbl_jig_start_delay, 1, 0)
        grid.addWidget(self.jig_start_delay_spin, 1, 1)

        self.jig_clear_on_press_checkbox = QCheckBox("Clear result when JIG is pressed")
        self.jig_clear_on_press_checkbox.setToolTip(
            "Keep the result after the JIG is released and clear it on the next press."
        )
        grid.addWidget(self.jig_clear_on_press_checkbox, 2, 0, 1, 2)

        self._update_continuous_widgets()
        return self.continuous_group

    # Continuous download needs the CTS/RTS lines of a UART port: it and USB download are
    # never checked together, also when loaded from Settings.json, so that factory mode
    # (both checkboxes locked) cannot be left with a combination the Download check rejects.
    def _on_continuous_download_changed(self, checked):
        if checked and self.usb_download_checkbox.isChecked():
            self.usb_download_checkbox.setChecked(False)
        self._update_continuous_widgets()

    def _on_usb_download_changed(self, checked):
        if checked and self.continuous_download_checkbox.isChecked():
            self.continuous_download_checkbox.setChecked(False)

    def _update_continuous_widgets(self):
        enabled = (self.continuous_download_checkbox.isChecked()
                   and self.continuous_download_checkbox.isEnabled())
        for widget in (self._lbl_jig_start_delay, self.jig_start_delay_spin,
                       self.jig_clear_on_press_checkbox):
            widget.setEnabled(enabled)

    def create_device_list_layout(self):
        root_layout = QVBoxLayout()

        # Header row: "Check: All None" on left, "Progress" label on right
        header_layout = QHBoxLayout()
        self._lbl_check = QLabel("Check :")
        header_layout.addWidget(self._lbl_check)
        self.all_label = QLabel("<a href='#'>All</a>")
        self.none_label = QLabel("<a href='#'>None</a>")
        header_layout.addWidget(self.all_label)
        header_layout.addWidget(self.none_label)
        header_layout.addStretch()
        self.total_time_label = QLabel("Total: --:--")
        header_layout.addWidget(self.total_time_label)
        header_layout.addSpacing(20)
        root_layout.addLayout(header_layout)

        # Scroll area containing one row-widget per port.
        # Each row: [QCheckBox (stretch 1)] [timer fixed 42px] [PortProgressWidget fixed 200px]
        self._port_rows_container = QWidget()
        self._port_rows_layout = QVBoxLayout(self._port_rows_container)
        self._port_rows_layout.setSpacing(3)
        self._port_rows_layout.setContentsMargins(4, 4, 4, 4)
        self._port_rows_layout.addStretch()

        scroll = QScrollArea()
        scroll.setWidgetResizable(True)
        scroll.setWidget(self._port_rows_container)
        scroll.setFrameShape(QFrame.Shape.StyledPanel)
        scroll.setFocusPolicy(Qt.FocusPolicy.NoFocus)

        root_layout.addWidget(scroll)
        return root_layout

    def setup_connections(self):
        self.scan_button.clicked.connect(lambda: self.scan_and_populate_devices())
        self.detect_layout_button.clicked.connect(self._on_detect_layout_clicked)
        self.download_button.clicked.connect(self._on_download_button_clicked)
        self.verify_button.clicked.connect(self._on_verify_button_clicked)
        self.continuous_download_checkbox.stateChanged.connect(
            lambda state: self._on_continuous_download_changed(state == Qt.CheckState.Checked.value)
        )
        self.usb_download_checkbox.stateChanged.connect(
            lambda state: self._on_usb_download_changed(state == Qt.CheckState.Checked.value)
        )
        self.browse_button.clicked.connect(self.browse_image_file)
        self.profile_browse_button.clicked.connect(self.open_profile_file)
        self.factory_mode_checkbox.stateChanged.connect(
            lambda state: self._apply_factory_mode(state == Qt.CheckState.Checked.value)
        )
        self.save_log_checkbox.stateChanged.connect(
            lambda state: self._on_save_log_changed(state == Qt.CheckState.Checked.value)
        )
        self.lang_checkbox.stateChanged.connect(
            lambda state: self._toggle_language(state == Qt.CheckState.Checked.value)
        )
        self.all_label.linkActivated.connect(self.check_all_devices)
        self.none_label.linkActivated.connect(self.uncheck_all_devices)

    # ── Port list population ───────────────────────────────────────────────

    def scan_and_populate_devices(self, filter_ports=None):
        """扫描串口设备并填充列表。

        filter_ports: 若提供，则只显示其中在当前扫描结果内的端口（用于启动时恢复）。
                      为 None 时不过滤，显示全部扫描结果。
        """
        checked_ports = {
            device for device, checkbox, _, _ in self._port_rows
            if checkbox.isChecked()
        }
        had_rows = bool(self._port_rows)
        try:
            from base import port_scanner
        except ImportError:
            self.status_bar.showMessage("Error: pyserial not installed.")
            return

        use_usb = self.usb_download_checkbox.isChecked()
        port_type = port_scanner.PORT_TYPE_USB if use_usb else port_scanner.PORT_TYPE_UART
        available_ports = port_scanner.scan_serial_ports(port_type)

        if filter_ports is not None:
            allowed = set(filter_ports)
            available_ports = [p for p in available_ports if p.device in allowed]

        def port_sort_key(port_info):
            slot_id = self._port_slot_map.get(port_info.device)
            if isinstance(slot_id, int) and slot_id > 0:
                return (0, slot_id, port_scanner.natural_port_key(port_info.device))
            return (1, 0, port_scanner.natural_port_key(port_info.device))

        available_ports.sort(key=port_sort_key)

        # Clear existing rows (preserve the trailing stretch item)
        while self._port_rows_layout.count() > 1:
            item = self._port_rows_layout.takeAt(0)
            if item.widget():
                item.widget().deleteLater()
        self._port_rows = []

        for port_info in available_ports:
            label = port_scanner.format_port_label(port_info)

            row_widget = QWidget()
            # Smaller font so 20 rows fit in the default window height without scrolling.
            row_font = QFont(row_widget.font())
            row_font.setPointSizeF(8)
            row_widget.setFont(row_font)
            row_layout = QHBoxLayout(row_widget)
            row_layout.setContentsMargins(4, 0, 4, 0)

            checkbox = QCheckBox(label)
            if had_rows and port_info.device in checked_ports:
                checkbox.setChecked(True)
            slot_id = self._port_slot_map.get(port_info.device)
            if isinstance(slot_id, int) and slot_id > 0:
                checkbox.setText(f"[{slot_id:02d}]  {label}")
            checkbox.setFont(row_font)
            timer_label = QLabel("--:--")
            timer_label.setFont(row_font)
            timer_label.setFixedWidth(42)
            timer_label.setAlignment(Qt.AlignmentFlag.AlignCenter)
            progress = PortProgressWidget()
            progress.setFont(row_font)
            progress.setFixedWidth(200)
            progress.setFixedHeight(16)

            row_layout.addWidget(checkbox, 1)
            row_layout.addWidget(timer_label)
            row_layout.addWidget(progress)

            # Insert before the trailing stretch
            self._port_rows_layout.insertWidget(
                self._port_rows_layout.count() - 1, row_widget
            )
            self._port_rows.append((port_info.device, checkbox, timer_label, progress))

        self.status_bar.showMessage(
            self.image_line_edit.text().strip() or "No image selected"
        )

    def _on_detect_layout_clicked(self):
        if self._detect_layout_worker is not None and self._detect_layout_worker.isRunning():
            return

        if self._active_workers:
            return

        cn_mode = self.lang_checkbox.isChecked()
        if not getattr(self, "profile_info", None):
            QMessageBox.warning(
                self,
                "缺少 Profile" if cn_mode else "Missing Profile",
                "请先加载设备 Profile。" if cn_mode else "Please load a device profile first.",
            )
            return

        ports = [device for device, _, _, _ in self._port_rows]
        if not ports:
            QMessageBox.warning(
                self,
                "无设备" if cn_mode else "No Device",
                "请先扫描串口设备。" if cn_mode else "Please scan serial devices first.",
            )
            return

        try:
            id_address = int(self.addr_hex_edit.text(), 16)
        except ValueError:
            QMessageBox.warning(
                self,
                "地址错误" if cn_mode else "Invalid Address",
                "金板 ID 地址不是有效十六进制数。" if cn_mode
                else "The golden-board ID address is not a valid hex value.",
            )
            return

        if id_address < int(self.profile_info.flash_start_address):
            QMessageBox.warning(
                self,
                "地址错误" if cn_mode else "Invalid Address",
                "金板 ID 必须烧录在 Flash 地址。" if cn_mode
                else "The golden-board ID must be stored at a flash address.",
            )
            return

        self.detect_layout_button.setEnabled(False)
        self.scan_button.setEnabled(False)
        self.download_button.setEnabled(False)
        self.verify_button.setEnabled(False)
        self.status_bar.showMessage(
            (f"正在从 {id_address:#010x} 检测金板布局..."
             if self.lang_checkbox.isChecked() else
             f"Detecting golden-board layout at {id_address:#010x}...")
        )

        self._detect_layout_worker = DetectLayoutWorker(
            ports=ports,
            profile_info=self.profile_info,
            settings=self._build_settings(),
            id_address=id_address,
            baudrate=int(self.baudrate_combo.currentText()),
        )
        self._detect_layout_worker.layout_detected.connect(self._on_detect_layout_finished)
        self._detect_layout_worker.finished.connect(self._on_detect_layout_worker_finished)
        self._detect_layout_worker.start()

    def _on_detect_layout_worker_finished(self):
        worker = self._detect_layout_worker
        self._detect_layout_worker = None
        if worker is not None:
            worker.deleteLater()

    def _on_detect_layout_finished(self, detected, errors):
        self.scan_button.setEnabled(True)
        self.download_button.setEnabled(True)
        self.verify_button.setEnabled(True)
        self.detect_layout_button.setEnabled(
            not self.factory_mode_checkbox.isChecked()
        )

        slot_counts = {}
        for slot_id in detected.values():
            slot_counts[slot_id] = slot_counts.get(slot_id, 0) + 1
        duplicate_slots = sorted(
            slot_id for slot_id, count in slot_counts.items() if count > 1
        )
        if duplicate_slots:
            cn_mode = self.lang_checkbox.isChecked()
            slots = ", ".join(str(slot_id) for slot_id in duplicate_slots)
            QMessageBox.warning(
                self,
                "布局检测失败" if cn_mode else "Layout Detection Failed",
                (f"检测到重复金板编号：{slots}。映射未保存。"
                 if cn_mode else
                 f"Duplicate golden-board IDs detected: {slots}. The mapping was not saved."),
            )
            self.status_bar.showMessage(
                "检测布局失败：金板编号重复。" if cn_mode
                else "Layout detection failed: duplicate golden-board IDs."
            )
            return

        if errors:
            cn_mode = self.lang_checkbox.isChecked()
            details = "\n".join(f"{port}: {error}" for port, error in sorted(errors.items()))
            QMessageBox.warning(
                self,
                "布局检测失败" if cn_mode else "Layout Detection Failed",
                (("以下端口未能识别金板，映射未保存：\n\n" if cn_mode else
                  "The following ports could not identify a golden board; the mapping was not saved:\n\n")
                 + details),
            )
            self.status_bar.showMessage(
                "检测布局失败：存在未识别端口。" if cn_mode
                else "Layout detection failed: one or more ports were not identified."
            )
            return

        self._port_slot_map = dict(detected)
        detected_ports = set(detected)
        self._saved_ports = [
            port for port in (self._saved_ports or []) if port not in detected_ports
        ] + [
            port for port, _ in sorted(detected.items(), key=lambda item: item[1])
        ]
        self.scan_and_populate_devices()
        self.save_settings()

        cn_mode = self.lang_checkbox.isChecked()
        mapping = "\n".join(
            f"DEV{slot_id} = {port}"
            for port, slot_id in sorted(detected.items(), key=lambda item: item[1])
        )
        QMessageBox.information(
            self,
            "布局检测完成" if cn_mode else "Layout Detected",
            (("已保存工位与串口映射：\n\n" if cn_mode else
              "The slot-to-port mapping was saved:\n\n") + mapping),
        )
        self.status_bar.showMessage(
            "检测布局完成。" if cn_mode else "Layout detection completed."
        )

    def check_all_devices(self, _=None):
        for _, cb, _, _ in self._port_rows:
            cb.setChecked(True)

    def uncheck_all_devices(self, _=None):
        for _, cb, _, _ in self._port_rows:
            cb.setChecked(False)

    # ── Download ───────────────────────────────────────────────────────────

    def _on_download_button_clicked(self):
        if self._jig_session is not None:
            self.stop_continuous_download()
        else:
            self.start_download()

    def _on_verify_button_clicked(self):
        if self._jig_session is None and not self._running_workers:
            self.start_download(verify=True)

    def start_download(self, verify=False):
        """Start a download on the checked ports, or with verify, verify the images in flash
        instead (one run, never continuous)."""
        cn_mode = self.lang_checkbox.isChecked()
        if not getattr(self, "profile_info", None):
            QMessageBox.warning(self, "Missing Profile", "Please load a device profile first.")
            return

        image_path = self.image_line_edit.text().strip()
        if not image_path or (not os.path.isfile(image_path) and not os.path.isdir(image_path)):
            QMessageBox.warning(self, "Missing Image", "Please select a valid image file or directory.")
            return

        try:
            start_address = int(self.addr_hex_edit.text(), 16)
        except ValueError:
            QMessageBox.warning(self, "Invalid Address", "Start address is not a valid hex value.")
            return

        checked_rows = [
            (i, device)
            for i, (device, cb, _, _) in enumerate(self._port_rows)
            if cb.isChecked()
        ]

        if not checked_rows:
            QMessageBox.warning(self, "No Device", "Please select at least one device.")
            return

        continuous = (not verify) and self.continuous_download_checkbox.isChecked()
        if continuous and self.usb_download_checkbox.isChecked():
            QMessageBox.warning(
                self,
                "不支持连续烧录" if cn_mode else "Continuous Download Unsupported",
                ("USB 下载不支持连续烧录（治具检测依赖串口 CTS/RTS），"
                 "请取消 USB 下载或在配置页关闭连续烧录。"
                 if cn_mode else
                 "Continuous download needs the CTS/RTS lines of a serial port and does not "
                 "support USB download. Uncheck USB Download or disable continuous download "
                 "in the Configuration tab."),
            )
            return

        # Build RtSettings from file then override with GUI selections
        settings = self._build_settings()

        baudrate = int(self.baudrate_combo.currentText())
        chip_erase = self.chip_erase_checkbox.isChecked()

        # Sync the (editable) Layout table back into self.profile_info so the
        # run uses the user's edits — including Image Name / Address / Memory
        # Type and the Mandatory / Full Erase selection.
        sync_errors = self._sync_table_to_profile()
        if sync_errors:
            QMessageBox.warning(
                self, "Invalid Layout",
                f"Please fix the following before {'verifying' if verify else 'downloading'}:\n\n"
                + "\n".join(sync_errors),
            )
            return

        # Whether to split a single (merged) image by the profile layout is
        # controlled by the config checkbox. When on, expand_merged_image emits
        # only the partitions marked mandatory in the Layout table; when off, the
        # whole image is programmed into flash as-is.
        split_by_layout = self.split_single_image_by_layout_checkbox.isChecked()

        self._jig_session = None
        if continuous:
            self._jig_session = JigSession(
                start_delay_s=self.jig_start_delay_spin.value() / 1000,
                debounce_s=self._jig_debounce_s,
            )

        self._verify_session = verify
        self._verify_hashes = {}
        self._verify_errors = {}
        self._verify_result_label.clear()
        self._verify_result_label.setToolTip("")
        self.scan_button.setEnabled(False)
        self.detect_layout_button.setEnabled(False)
        self.verify_button.setEnabled(False)
        if continuous:
            # The Download button turns into Stop for the continuous session;
            # everything a running session depends on is locked meanwhile.
            self.download_button.setText("停止" if cn_mode else "Stop")
            self._set_session_inputs_locked(True)
        else:
            self.download_button.setEnabled(False)
        self._active_workers = len(checked_rows)
        self._active_batch_log_file = self._log_file

        # Start total elapsed timer
        self._total_start = time.monotonic()
        self._total_timer = QTimer(self)
        self._total_timer.timeout.connect(self._update_total_timer)
        self._total_timer.start(500)
        prefix = "Total: " if not cn_mode else "总计："
        self.total_time_label.setText(f"{prefix}00:00")

        # Stop any leftover per-port timers from a previous run
        for t in self._port_timers.values():
            t.stop()
        self._port_timers.clear()
        self._port_starts.clear()

        pending_workers = []
        for row, port in checked_rows:
            _, _, timer_lbl, prog = self._port_rows[row]
            if continuous:
                timer_lbl.setText("--:--")
                prog.set_waiting(self._jig_waiting_text())
            else:
                self._start_port_timer(row)

            worker = DownloadWorker(
                port=port,
                baudrate=baudrate,
                profile_info=self.profile_info,
                settings=deepcopy(settings),
                image_path=image_path,
                start_address=start_address,
                chip_erase=chip_erase,
                split_by_layout=split_by_layout,
                log_file=self._log_file,
                log_level=settings.log_level,
                jig_session=self._jig_session,
                verify=verify,
                parent=self,
            )
            pending_workers.append((row, worker))
            self._running_workers.add(worker)
            if not continuous:
                self._workers_pending_result.add(worker)
            worker.progress_updated.connect(
                lambda pct, r=row: self._on_download_progress(r, pct)
            )
            worker.result_ready.connect(
                lambda ok, msg, r=row, w=worker: self._on_download_finished(
                    r, w, ok, msg
                )
            )
            worker.verify_hashes.connect(
                lambda results, r=row, p=port: self._verify_hashes.__setitem__((r, p), results)
            )
            worker.jig_pressed.connect(
                lambda r=row, w=worker: self._on_jig_pressed(r, w)
            )
            worker.cycle_started.connect(
                lambda r=row, w=worker: self._on_jig_cycle_started(r, w)
            )
            worker.jig_released.connect(
                lambda r=row: self._on_jig_released(r)
            )
            worker.jig_stopped.connect(
                lambda r=row: self._on_jig_stopped(r)
            )
            worker.finished.connect(
                lambda r=row, w=worker: self._on_worker_thread_finished(r, w)
            )

        if continuous:
            self.status_bar.showMessage(
                "连续烧录已启动，请压下治具开始烧录。" if cn_mode
                else "Continuous download started. Press the JIG to start downloading."
            )

        for _, worker in pending_workers:
            worker.start()

    def stop_continuous_download(self):
        """Stop the continuous session; downloads in progress run to completion."""
        if self._jig_session is None or self._jig_session.is_stopped():
            return
        self._jig_session.stop()
        cn_mode = self.lang_checkbox.isChecked()
        self.download_button.setEnabled(False)
        self.status_bar.showMessage(
            "正在停止连续烧录，等待进行中的烧录完成..." if cn_mode
            else "Stopping continuous download, waiting for running downloads to finish..."
        )

    def _jig_waiting_text(self):
        return "等待治具" if self.lang_checkbox.isChecked() else "Wait JIG"

    def _jig_stopped_text(self):
        return "已停止" if self.lang_checkbox.isChecked() else "Stopped"

    def _set_session_inputs_locked(self, locked):
        """Lock the inputs a running continuous session depends on; unlocking
        restores the state implied by factory mode."""
        self.main_tab_widget.tabBar().setEnabled(not locked)
        for widget in (self.browse_button, self.image_line_edit, self.all_label,
                       self.none_label, self.usb_download_checkbox, self.lang_checkbox):
            widget.setEnabled(not locked)
        for _, checkbox, _, _ in self._port_rows:
            checkbox.setEnabled(not locked)
        if locked:
            for widget in (self.baudrate_combo, self.addr_hex_edit, self.len_hex_edit,
                           self.chip_erase_checkbox):
                widget.setEnabled(False)
        else:
            self._apply_factory_mode(self.factory_mode_checkbox.isChecked())

    def _start_port_timer(self, row):
        if row in self._port_timers:
            self._port_timers.pop(row).stop()
        self._port_rows[row][2].setText("00:00")
        self._port_rows[row][3].reset()
        self._port_starts[row] = time.monotonic()
        pt = QTimer(self)
        pt.timeout.connect(lambda r=row: self._update_port_timer(r))
        pt.start(500)
        self._port_timers[row] = pt

    def _stop_port_timer(self, row):
        if row in self._port_timers:
            self._port_timers.pop(row).stop()
        self._update_port_timer(row)  # one last tick to show final value

    def _on_jig_pressed(self, row: int, worker):
        """Clear the previous result as soon as the press is confirmed, before the
        start delay; the timer starts with the download (_on_jig_cycle_started)."""
        if worker not in self._running_workers:
            return
        if 0 <= row < len(self._port_rows):
            self._port_starts.pop(row, None)
            self._port_rows[row][2].setText("00:00")
            self._port_rows[row][3].reset()

    def _on_jig_cycle_started(self, row: int, worker):
        if worker not in self._running_workers:
            return
        self._workers_pending_result.add(worker)
        if 0 <= row < len(self._port_rows):
            self._start_port_timer(row)

    def _on_jig_stopped(self, row: int):
        """Stopped during the start delay: the pressed board was not downloaded,
        not counted as a pass or a fail."""
        if 0 <= row < len(self._port_rows):
            self._port_starts.pop(row, None)
            self._port_rows[row][2].setText("--:--")
            self._port_rows[row][3].set_waiting(self._jig_stopped_text())

    def _on_jig_released(self, row: int):
        if self.jig_clear_on_press_checkbox.isChecked():
            return
        if 0 <= row < len(self._port_rows):
            self._port_starts.pop(row, None)
            self._port_rows[row][2].setText("--:--")
            self._port_rows[row][3].set_waiting(self._jig_waiting_text())

    def _load_rt_settings(self) -> RtSettings:
        """Load Settings.json into an RtSettings object (empty defaults if file absent).
        Defaults too if the file cannot be loaded, then _settings_load_failed is set."""
        path = self._settings_path()
        self._settings_load_failed = False
        try:
            if os.path.exists(path):
                dt = JsonUtils.load_from_file(path, need_decrypt=False)
                return RtSettings(**(dt or {}))
        except Exception:
            self._settings_load_failed = True
        return RtSettings(**{})

    def _build_settings(self) -> RtSettings:
        """Build an RtSettings for a download run: load from file, override session fields."""
        settings = self._load_rt_settings()

        settings.post_process = self.post_process_combo.currentData() or "NONE"

        settings.log_level = self.log_level_combo.currentData() or "info"
        settings.save_log = self.save_log_checkbox.isChecked()
        settings.auto_program_spic_addr_mode_4byte = int(self.auto_program_spic_addr_mode_4byte_checkbox.isChecked())
        settings.auto_switch_to_download_mode_with_dtr_rts = int(self.auto_switch_to_download_mode_with_dtr_rts_checkbox.isChecked())
        settings.auto_reset_device_with_dtr_rts = int(self.auto_reset_device_with_dtr_rts_checkbox.isChecked())

        return settings

    def _on_download_progress(self, row: int, pct: int):
        if 0 <= row < len(self._port_rows):
            self._port_rows[row][3].set_progress(pct)

    def _on_download_finished(self, row: int, worker, success: bool, msg: str):
        if worker not in self._workers_pending_result:
            return

        self._workers_pending_result.discard(worker)
        if not self._verify_session:
            self._record_download_result(success)
        elif not success:
            self._record_verify_error(row, msg)

        if 0 <= row < len(self._port_rows):
            self._port_rows[row][3].set_done(success, msg)
            # Stop per-port timer; freeze label at final elapsed time
            self._stop_port_timer(row)

    def _on_worker_thread_finished(self, row: int, worker):
        if worker not in self._running_workers:
            return

        if worker in self._workers_pending_result:
            message = "Worker exited without a download result"
            self._workers_pending_result.discard(worker)
            if not self._verify_session:
                self._record_download_result(False)
            else:
                self._record_verify_error(row, message)
            if 0 <= row < len(self._port_rows):
                self._port_rows[row][3].set_done(False, message)
                self._stop_port_timer(row)
        elif self._jig_session is not None and 0 <= row < len(self._port_rows):
            prog = self._port_rows[row][3]
            if not self._jig_session.is_stopped():
                prog.set_done(False, "Continuous download stopped unexpectedly, see log")
            elif prog.bar.format() == self._jig_waiting_text():
                # Stopped while waiting for the JIG: drop the waiting indicator.
                prog.bar.setFormat("Idle")

        self._running_workers.remove(worker)
        self._active_workers = len(self._running_workers)
        worker.deleteLater()
        if self._active_workers == 0:
            if self._total_timer:
                self._total_timer.stop()
                self._total_timer = None
            self._update_total_timer()  # one last tick
            if self._jig_session is not None:
                self._jig_session = None
                self._set_session_inputs_locked(False)
                self.download_button.setText(
                    "下载" if self.lang_checkbox.isChecked() else "Download"
                )
            self.download_button.setEnabled(True)
            self.verify_button.setEnabled(True)
            self.scan_button.setEnabled(True)
            self.detect_layout_button.setEnabled(
                not self.factory_mode_checkbox.isChecked()
            )
            if self._session_total and not self._verify_session:
                self._append_statistics_to_download_log(
                    self._active_batch_log_file
                )
            self._active_batch_log_file = None
            cn_mode = self.lang_checkbox.isChecked()
            if self._verify_session:
                self._show_verify_result(cn_mode)
            else:
                self.status_bar.showMessage("下载完成。" if cn_mode else "Download finished.")
            self._verify_session = False

    def _record_verify_error(self, row: int, message: str):
        port = self._port_rows[row][0] if 0 <= row < len(self._port_rows) else ""
        self._verify_errors[(row, port)] = message

    def _show_verify_result(self, cn_mode):
        """Show PASS or FAIL of the verify in the status bar, PASS only when all the ports passed.
        The tooltip lists the SHA-256 of each image: Tool, of the image file, and Device,
        calculated by the flashloader, per port unless all the ports got the same."""
        pass_color, fail_color = "#2e7d32", "#c62828"
        tool = {}
        devices = []
        # A mismatch is marked at its digest, the other failures are listed with their message
        errors = dict(self._verify_errors)
        for key, results in sorted(self._verify_hashes.items()):
            for r in results:
                tool.setdefault(r["name"], r["expected"])
            if results:
                devices.append((key[1], [(r["name"], r["digest"], r["ok"]) for r in results]))
            if not all(r["ok"] for r in results):
                errors.pop(key, None)

        def section(title, digests):
            rows = f"<tr><td colspan='2'><b>{html.escape(title)}</b></td></tr>"
            for name, digest, ok in digests:
                value = f"<span style='font-family:Consolas,monospace'>{digest}</span>"
                if not ok:
                    value = f"<span style='color:{fail_color}'>{value}&nbsp;&nbsp;{'不一致' if cn_mode else 'mismatch'}</span>"
                rows += (f"<tr><td style='white-space:nowrap'>&nbsp;&nbsp;{html.escape(name)}:&nbsp;</td>"
                         f"<td style='white-space:nowrap'>{value}</td></tr>")
            return rows

        tip = ""
        if tool:
            tip += "<tr><td colspan='2'><b>SHA-256</b></td></tr>"
            tip += section("Tool:", [(name, digest, True) for name, digest in tool.items()])
            if not errors and all(digests == devices[0][1] for _, digests in devices):
                tip += section("Device:", devices[0][1])
            else:
                for port, digests in devices:
                    tip += section(f"Device ({port}):", digests)
        for (_, port), message in sorted(errors.items()):
            message = html.escape(message).replace("\n", "<br>")
            tip += f"<tr><td colspan='2' style='color:{fail_color}'>{html.escape(port)}: {message}</td></tr>"

        if self._verify_errors:
            text, color = "校验失败" if cn_mode else "Verify FAIL", fail_color
        else:
            text, color = "校验通过" if cn_mode else "Verify PASS", pass_color
        # The info sign tells that there are details to hover on
        text = f"<span style='color:{color}'><b>{text}</b></span>" + ("&nbsp;&nbsp;&#9432;" if tip else "")
        # A temporary message hides the normal status bar widgets; clearMessage() does not show
        # them again when the message is already empty
        self.status_bar.clearMessage()
        self._verify_result_label.setText(text)
        self._verify_result_label.setToolTip(f"<table>{tip}</table>" if tip else "")
        self._verify_result_label.show()

    def _record_download_result(self, success: bool):
        self._session_total += 1
        if success:
            self._session_success += 1
        self._update_session_statistics_label()

    def _append_statistics_to_download_log(self, log_file):
        if not log_file:
            return

        pass_rate = self._session_success * 100.0 / self._session_total
        line = (
            f"[{time.strftime('%Y-%m-%d %H:%M:%S')}][I] [Statistics]"
            f"Flash Statistics: Total={self._session_total}, "
            f"Success={self._session_success}, Pass Rate={pass_rate:.2f}%\n"
        )
        try:
            with open(log_file, "a", encoding="utf-8") as stream:
                stream.write(line)
                stream.flush()
                os.fsync(stream.fileno())
        except (OSError, ValueError) as error:
            self.status_bar.showMessage(
                ("警告：无法写入烧录统计：" if self.lang_checkbox.isChecked()
                 else "Warning: failed to write flash statistics: ")
                + str(error)
            )

    def _update_session_statistics_label(self):
        pass_rate = (
            f"{self._session_success * 100.0 / self._session_total:.2f}%"
            if self._session_total else "--"
        )
        if self.lang_checkbox.isChecked():
            text = (
                f"本次烧录：{self._session_total}  |  成功：{self._session_success}"
                f"  |  直通率：{pass_rate}"
            )
        else:
            text = (
                f"Session Total: {self._session_total}  |  Passed: {self._session_success}"
                f"  |  Pass Rate: {pass_rate}"
            )
        self._session_statistics_label.setText(text)

    def _update_total_timer(self):
        elapsed = int(time.monotonic() - self._total_start)
        m, s = divmod(elapsed, 60)
        prefix = "Total: " if not self.lang_checkbox.isChecked() else "总计："
        self.total_time_label.setText(f"{prefix}{m:02d}:{s:02d}")

    def _update_port_timer(self, row: int):
        if row not in self._port_starts:
            return
        elapsed = int(time.monotonic() - self._port_starts[row])
        m, s = divmod(elapsed, 60)
        if 0 <= row < len(self._port_rows):
            self._port_rows[row][2].setText(f"{m:02d}:{s:02d}")

    # ── File / profile helpers ─────────────────────────────────────────────

    def _app_root_dir(self):
        """Tool's root directory: the executable folder when frozen, else the
        project root (the parent of this ``app`` package)."""
        if getattr(sys, 'frozen', False):
            return os.path.dirname(sys.executable)
        return os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

    def _start_dir(self, current):
        """Directory a file dialog should open in, based on an existing path.

        Returns the path itself if it is a directory, its parent directory if
        it points at a file (or a not-yet-existing path under a real folder),
        or the tool's root directory when the input is empty/invalid.
        """
        current = (current or "").strip()
        if os.path.isdir(current):
            return current
        if current:
            parent = os.path.dirname(current)
            if os.path.isdir(parent):
                return parent
        return self._app_root_dir()

    def _start_location(self, current):
        """Start location for an open-file dialog.

        Returns the file path itself when it exists so the dialog preselects
        it; otherwise falls back to :meth:`_start_dir`.
        """
        current = (current or "").strip()
        if os.path.isfile(current):
            return current
        return self._start_dir(current)

    def browse_image_file(self):
        menu = QMenu(self)
        file_action = menu.addAction("Select Image File (.bin)...")
        dir_action  = menu.addAction("Select Image Directory...")
        action = menu.exec(
            self.browse_button.mapToGlobal(self.browse_button.rect().bottomLeft())
        )

        if action == file_action:
            file_path, _ = QFileDialog.getOpenFileName(
                self, "Select Image File",
                self._start_location(self.image_line_edit.text()),
                "Binary Files (*.bin);;All Files (*)"
            )
            if file_path:
                self.image_line_edit.setText(file_path)
                self.len_hex_edit.setText(f"0x{os.path.getsize(file_path):X}")

        elif action == dir_action:
            dir_path = QFileDialog.getExistingDirectory(
                self, "Select Image Directory",
                self._start_dir(self.image_line_edit.text())
            )
            if dir_path:
                self.image_line_edit.setText(dir_path)
                self.len_hex_edit.setText("0x0")

    def open_profile_file(self):
        file_path, _ = QFileDialog.getOpenFileName(
            self, "Select Device Profile",
            self._start_location(self.profile_line_edit.text()),
            "Device Profile (*.rdev);;All Files (*)"
        )
        if not file_path:
            return
        error = self._apply_profile_from_path(file_path)
        if error:
            QMessageBox.critical(self, "Load Profile Failed", error)
            return
        # Clear image-related fields — they may not be compatible with the new profile.
        self.image_line_edit.clear()
        self.len_hex_edit.setText("0x0")

    # Device profile partition types (MemoryInfo.PARTITION_TYPE_*): the profile does not
    # tell NOR from NAND, a FLASH partition is downloaded to the flash type of the device
    _PARTITION_TYPE_NAMES = {
        MemoryInfo.PARTITION_TYPE_RAM: "RAM",
        MemoryInfo.PARTITION_TYPE_FLASH: "FLASH",
        MemoryInfo.PARTITION_TYPE_SECOND_FLASH: "SECOND FLASH",
    }

    @staticmethod
    def _memory_type_str(memory_type):
        return MPFlashToolMain._PARTITION_TYPE_NAMES.get(memory_type, str(memory_type))

    @staticmethod
    def _memory_type_from_str(text):
        """Parse a Partition Type cell back to its int code.

        Accepts a name ("FLASH", case-insensitive, also "SECOND_FLASH") or a
        numeric string; returns None when the value cannot be understood.
        """
        names = {name: code for code, name in MPFlashToolMain._PARTITION_TYPE_NAMES.items()}
        t = " ".join((text or "").strip().upper().replace("_", " ").split())
        if t in names:
            return names[t]
        try:
            value = int(t, 0)
        except (TypeError, ValueError):
            return None
        return value if value in MPFlashToolMain._PARTITION_TYPE_NAMES else None

    @staticmethod
    def _parse_address(text):
        """Parse a hex/decimal address cell; returns None when invalid."""
        try:
            return int(str(text).strip(), 0)
        except (TypeError, ValueError):
            return None

    def _sync_table_to_profile(self):
        """Copy the Layout table edits back into self.profile_info.images.

        Returns a list of human-readable error strings for any cell whose value
        could not be parsed; those cells keep the profile's previous value.
        """
        errors = []
        if self.profile_info is None:
            return errors
        for i, image in enumerate(self.profile_info.images):
            name_item = self.profile_image_table.item(i, 1)
            start_item = self.profile_image_table.item(i, 2)
            end_item = self.profile_image_table.item(i, 3)
            mtype_item = self.profile_image_table.item(i, 4)

            if name_item is not None:
                image.image_name = name_item.text().strip()

            if start_item is not None:
                start = self._parse_address(start_item.text())
                if start is None:
                    errors.append(f"Row {i + 1}: invalid Start Address '{start_item.text()}'")
                else:
                    image.start_address = start

            if end_item is not None:
                end = self._parse_address(end_item.text())
                if end is None:
                    errors.append(f"Row {i + 1}: invalid End Address '{end_item.text()}'")
                else:
                    image.end_address = end

            if mtype_item is not None:
                mtype = self._memory_type_from_str(mtype_item.text())
                if mtype is None:
                    errors.append(f"Row {i + 1}: invalid Partition Type '{mtype_item.text()}'")
                else:
                    image.memory_type = mtype

            if i < len(self._layout_mandatory_checkboxes):
                image.mandatory = self._layout_mandatory_checkboxes[i].isChecked()
            if i < len(self._layout_full_erase_checkboxes):
                image.full_erase = self._layout_full_erase_checkboxes[i].isChecked()
        return errors

    def _write_profile_back(self):
        """Persist the (possibly edited) layout back into the profile file.

        Updates only the per-image fields in the raw JSON so any other keys are
        preserved, then re-saves with the same encryption used on load. Best
        effort: failures are swallowed so closing the tool never blocks.
        """
        if (self.profile_info is None or not self.current_profile_path
                or self._profile_json is None):
            return
        try:
            # A profile older than 1.2.0 was converted on load (partition types, NAND
            # addresses based at 0x08000000): save it as 1.2.0, or it would be converted
            # again on the next load
            if self.profile_info.upgraded:
                self._profile_json["Version"] = self.profile_info.version
                self._profile_json["FlashStartAddress"] = self.profile_info.flash_start_address
                self._profile_json.pop("MemoryType", None)
            images = self._profile_json.get("Images", [])
            for i, image in enumerate(self.profile_info.images):
                if i >= len(images):
                    break
                entry = images[i]
                entry["ImageName"] = image.image_name
                entry["StartAddress"] = image.start_address
                entry["EndAddress"] = image.end_address
                entry["MemoryType"] = image.memory_type
                entry["FullErase"] = image.full_erase
                # The Layout table now reflects the profile's mandatory flag
                # as-is (no per-memory-type default), so persisting it round-trips
                # faithfully: untouched rows keep their value, edited rows are saved.
                entry["Mandatory"] = image.mandatory
            JsonUtils.save_to_file(
                self.current_profile_path, self._profile_json, need_encrypt=True
            )
        except Exception:
            pass

    def _update_window_title(self):
        """Set the window title based on current language and device label."""
        cn_mode = self.lang_checkbox.isChecked()
        title = self.tool_title_cn if cn_mode else self.tool_title
        if self._device_label:
            self.setWindowTitle(f"{title} v{self.app_version} ({self._device_label})")
        else:
            self.setWindowTitle(f"{title} v{self.app_version}")

    def _toggle_language(self, cn_mode):
        """Toggle all UI text between Chinese and English."""
        # ── Tab titles ────────────────────────────────────────────────────
        tab_titles = {
            0: ("布局", "Layout"),
            1: ("下载", "Download"),
            2: ("配置", "Configuration"),
        }
        for idx, (cn, en) in tab_titles.items():
            self.main_tab_widget.setTabText(idx, cn if cn_mode else en)

        # ── Window title ────────────────────────────────────────────────────
        self._update_window_title()

        # ── Layout tab ────────────────────────────────────────────────────
        self._lbl_profile.setText("Profile：" if cn_mode else "Profile:")
        self._lbl_image_layout.setText("布局：" if cn_mode else "Layout:")
        self.profile_browse_button.setText("浏览" if cn_mode else "Browse")
        self.profile_line_edit.setPlaceholderText(
            "选择 profile 文件 (.rdev)..." if cn_mode else "Select a profile (.rdev)..."
        )

        table_headers = [
            ("", ""),
            ("固件名", "Image Name"),
            ("起始地址 (Hex)", "Start Addr (Hex)"),
            ("结束地址 (Hex)", "End Addr (Hex)"),
            ("分区类型", "Partition Type"),
            ("全片擦除", "Full Erase"),
        ]
        for col, (cn, en) in enumerate(table_headers):
            item = self.profile_image_table.horizontalHeaderItem(col)
            if item:
                item.setText(cn if cn_mode else en)

        # ── Download tab ──────────────────────────────────────────────────
        self._lbl_baudrate.setText(" 波特率：" if cn_mode else " Baudrate:")
        self._lbl_image_dir.setText(" 固件/目录：" if cn_mode else " Image/Dir:")
        self.browse_button.setText("浏览" if cn_mode else "Browse")
        self._lbl_addr.setText(" 地址 (Hex)：" if cn_mode else " Addr (Hex):")
        self._lbl_len.setText(" 长度 (Hex)：" if cn_mode else " Len (Hex):")

        self.chip_erase_checkbox.setText("全片擦除" if cn_mode else "Chip Erase")
        self.usb_download_checkbox.setText("USB 下载" if cn_mode else "USB Download")
        self.scan_button.setText("扫描设备" if cn_mode else "Scan Devices")
        self.detect_layout_button.setText("端口映射排序" if cn_mode else "Reorder Port Mapping")
        self.download_button.setText("下载" if cn_mode else "Download")
        self.verify_button.setText("校验" if cn_mode else "Verify")

        self._lbl_check.setText("选择：" if cn_mode else "Check :")
        self.all_label.setText("<a href='#'>全选</a>" if cn_mode else "<a href='#'>All</a>")
        self.none_label.setText("<a href='#'>取消</a>" if cn_mode else "<a href='#'>None</a>")
        self.total_time_label.setText("总计：--:--" if cn_mode else "Total: --:--")
        self._update_session_statistics_label()

        # ── Configuration tab ─────────────────────────────────────────────
        self.factory_mode_checkbox.setText("工厂模式" if cn_mode else "Factory Mode")
        self.auto_program_spic_addr_mode_4byte_checkbox.setText(
            "自动编程 4 字节地址模式" if cn_mode else "Auto program 4-byte address mode"
        )
        self.auto_switch_to_download_mode_with_dtr_rts_checkbox.setText(
            "使用 DTR/RTS 自动进入下载模式" if cn_mode else "Auto enter download mode with DTR/RTS"
        )
        self.auto_reset_device_with_dtr_rts_checkbox.setText(
            "使用 DTR/RTS 自动复位设备" if cn_mode else "Auto reset device with DTR/RTS"
        )
        self.split_single_image_by_layout_checkbox.setText(
            "按 Profile 布局拆分单固件" if cn_mode else "Split single image by profile layout"
        )
        self.save_log_checkbox.setText("保存日志" if cn_mode else "Save Log")
        self.continuous_group.setTitle("连续烧录（治具）" if cn_mode else "Continuous Download (JIG)")
        self.continuous_download_checkbox.setText("启用" if cn_mode else "Enable")
        self._lbl_jig_start_delay.setText("启动延时 (ms)：" if cn_mode else "Start Delay (ms):")
        self.jig_start_delay_spin.setToolTip(
            "压下治具后拉低 RTS 并保持的时间，之后开始烧录。"
            if cn_mode else
            "How long RTS is held low after the JIG is pressed before the download starts."
        )
        self.jig_clear_on_press_checkbox.setText(
            "压下治具时清除结果" if cn_mode else "Clear result when JIG is pressed"
        )
        self.jig_clear_on_press_checkbox.setToolTip(
            "抬起治具后保留烧录结果，下次压下治具时再清除。"
            if cn_mode else
            "Keep the result after the JIG is released and clear it on the next press."
        )

        self._lbl_log_level.setText("日志级别：" if cn_mode else "Log Level:")
        self._lbl_post_process.setText("后处理：" if cn_mode else "Post Process:")

        # ── Combo items ───────────────────────────────────────────────────
        self._update_combo_items(self.log_level_combo, cn_mode, [
            ("致命", "Fatal", "fatal"),
            ("错误", "Error", "error"),
            ("警告", "Warning", "warning"),
            ("信息", "Info", "info"),
            ("调试", "Debug", "debug"),
        ])
        self._update_combo_items(self.post_process_combo, cn_mode, [
            ("无", "None", "NONE"),
            ("指示下载结果", "Indicate download result", "INDICATION"),
            ("复位设备", "Reset device", "RESET"),
            ("启动", "Boot", "BOOT"),
        ])

    @staticmethod
    def _update_combo_items(combo, cn_mode, triples):
        """Update combo box items to Chinese or English, preserving userData selection.

        triples: list of (cn_text, en_text, user_data)
        """
        current_data = combo.currentData()
        combo.blockSignals(True)
        combo.clear()
        for cn, en, data in triples:
            combo.addItem(cn if cn_mode else en, userData=data)
        # Restore current selection by userData
        if current_data is not None:
            idx = combo.findData(current_data)
            if idx >= 0:
                combo.setCurrentIndex(idx)
        combo.blockSignals(False)

    def _apply_profile_from_path(self, file_path):
        try:
            profile_json = JsonUtils.load_from_file(file_path)
            if profile_json is None:
                return "Failed to load profile file"
            version = Version(profile_json.get("Version") or "1.0.0")
            if version.to_tuple() < MinSupportedDeviceProfileVersion:
                return f"Unsupported device profile version {version.__repr__()}"
            self.profile_info = RtkDeviceProfile(**profile_json)
        except Exception as e:
            return str(e)
        # Keep the raw JSON so edits can be written back on close without
        # dropping any keys the object model does not track.
        self._profile_json = profile_json
        self.current_profile_path = file_path
        self.profile_line_edit.setText(file_path)

        # ── Populate image layout table ────────────────────────────────
        # Keep references to the per-row "mandatory" checkboxes so the download
        # flow can tell which layout regions the user selected.
        self._layout_mandatory_checkboxes = []
        self._layout_full_erase_checkboxes = []
        self.profile_image_table.setRowCount(len(self.profile_info.images))
        for i, image in enumerate(self.profile_info.images):
            # Mandatory checkbox (centered) — user-editable. Reflect the
            # profile's actual mandatory state as-is (no per-memory-type
            # special casing).
            cb = QCheckBox()
            cb.setChecked(image.mandatory)
            cb.setEnabled(True)
            cb_wrapper = QWidget()
            cb_layout = QHBoxLayout(cb_wrapper)
            cb_layout.addWidget(cb, 0, Qt.AlignmentFlag.AlignCenter)
            cb_layout.setContentsMargins(0, 0, 0, 0)
            self.profile_image_table.setCellWidget(i, 0, cb_wrapper)
            self._layout_mandatory_checkboxes.append(cb)

            self.profile_image_table.setItem(i, 1, QTableWidgetItem(image.image_name))
            self.profile_image_table.setItem(
                i, 2, QTableWidgetItem(f"0x{image.start_address:08X}")
            )
            self.profile_image_table.setItem(
                i, 3, QTableWidgetItem(f"0x{image.end_address:08X}")
            )
            self.profile_image_table.setItem(
                i, 4, QTableWidgetItem(self._memory_type_str(image.memory_type))
            )
            # Full Erase checkbox (centered) — user-editable
            fe_cb = QCheckBox()
            fe_cb.setChecked(image.full_erase)
            fe_cb.setEnabled(True)
            fe_wrapper = QWidget()
            fe_layout = QHBoxLayout(fe_wrapper)
            fe_layout.addWidget(fe_cb, 0, Qt.AlignmentFlag.AlignCenter)
            fe_layout.setContentsMargins(0, 0, 0, 0)
            self.profile_image_table.setCellWidget(i, 5, fe_wrapper)
            self._layout_full_erase_checkboxes.append(fe_cb)
        support_usb = self.profile_info.support_usb_download
        self.usb_download_checkbox.setEnabled(support_usb)
        if not support_usb:
            self.usb_download_checkbox.setChecked(False)
        filename_stem = os.path.splitext(os.path.basename(file_path))[0]
        self._device_label = filename_stem.split("_")[0]
        self._update_window_title()
        # The freshly created Layout checkboxes default to enabled; re-apply the
        # current factory mode state so they stay locked when factory mode is on
        # (e.g. after switching profiles while factory mode is enabled).
        self._apply_factory_mode(self.factory_mode_checkbox.isChecked())
        self.status_bar.showMessage(f"Profile: {file_path}")
        self._download_container.setEnabled(True)
        return None

    # ── Settings persistence ───────────────────────────────────────────────

    def _init_log_file(self):
        if not self.save_log_checkbox.isChecked():
            self._log_file = None
            return
        log_dir = os.path.join(self._app_root_dir(), "log")
        os.makedirs(log_dir, exist_ok=True)
        ts = time.strftime("%Y%m%d_%H%M%S")
        self._log_file = os.path.join(log_dir, f"{ts}.log")
        if self._version_logged_file == self._log_file:
            return
        try:
            with open(self._log_file, "a", encoding="utf-8") as stream:
                stream.write(
                    f"[{time.strftime('%Y-%m-%d %H:%M:%S')}][I] [GUI]"
                    f"AmebaMPFlashGUI Version: {self.app_version}\n"
                )
                stream.flush()
                os.fsync(stream.fileno())
            self._version_logged_file = self._log_file
        except OSError as error:
            self.status_bar.showMessage(
                ("警告：无法写入版本信息：" if self.lang_checkbox.isChecked()
                 else "Warning: failed to write version information: ")
                + str(error)
            )

    def _on_save_log_changed(self, checked):
        self.log_level_combo.setEnabled(checked)
        self._init_log_file()

    def _compute_window_height(self):
        """Startup window height from the GuiVisiblePorts setting.

        height = LIST_CHROME_HEIGHT + visible_ports * PORT_ROW_STRIDE, then:
          - floored at MIN_WINDOW_HEIGHT so a small count still shows a normal GUI,
          - capped at the available screen height so a huge count just maxes out.
        """
        visible = self.DEFAULT_VISIBLE_PORTS
        try:
            visible = max(1, int(self._load_rt_settings().gui_visible_ports))
        except Exception:
            pass

        height = self.LIST_CHROME_HEIGHT + visible * self.PORT_ROW_STRIDE

        # Lower clamp: don't shrink below a normal window.
        height = max(height, self.MIN_WINDOW_HEIGHT)

        # Upper clamp: never exceed the physical screen.
        screen = QGuiApplication.primaryScreen()
        if screen is not None:
            avail = screen.availableGeometry().height()
            height = min(height, avail - 40)
        return height

    def _settings_path(self):
        return os.path.join(self._app_root_dir(), "Settings.json")

    def save_settings(self):
        # Load existing settings so RT fields written by the CLI are preserved.
        settings = self._load_rt_settings()
        if self._settings_load_failed:
            # Saving now would reset every setting not shown in the GUI to its default
            return

        # Update GUI fields on the RtSettings object
        settings.profile = getattr(self, "current_profile_path", "")
        settings.port = [device for device, _, _, _ in self._port_rows]
        settings.baudrate = int(self.baudrate_combo.currentText())
        image_path = self.image_line_edit.text()
        if os.path.isdir(image_path):
            settings.image_dir = image_path
            settings.image = ""
        else:
            settings.image = image_path
            settings.image_dir = ""
        try:
            settings.address = int(self.addr_hex_edit.text(), 16)
        except ValueError:
            pass
        try:
            settings.length = int(self.len_hex_edit.text(), 16)
        except ValueError:
            pass
        settings.factory_mode = self.factory_mode_checkbox.isChecked()
        settings.chip_erase = self.chip_erase_checkbox.isChecked()
        settings.usb_download = self.usb_download_checkbox.isChecked()

        settings.post_process = self.post_process_combo.currentData() or "NONE"

        settings.log_level = self.log_level_combo.currentData() or "info"
        settings.save_log = self.save_log_checkbox.isChecked()
        settings.auto_program_spic_addr_mode_4byte = int(self.auto_program_spic_addr_mode_4byte_checkbox.isChecked())
        settings.auto_switch_to_download_mode_with_dtr_rts = int(self.auto_switch_to_download_mode_with_dtr_rts_checkbox.isChecked())
        settings.auto_reset_device_with_dtr_rts = int(self.auto_reset_device_with_dtr_rts_checkbox.isChecked())
        settings.split_single_image_by_layout = self.split_single_image_by_layout_checkbox.isChecked()
        settings.gui_language_zh = self.lang_checkbox.isChecked()
        settings.port_slot_map = dict(self._port_slot_map)
        settings.continuous_download = self.continuous_download_checkbox.isChecked()
        settings.jig_start_delay_in_second = self.jig_start_delay_spin.value() / 1000
        settings.jig_clear_result_on_press = self.jig_clear_on_press_checkbox.isChecked()

        try:
            JsonUtils.save_to_file(self._settings_path(), settings.to_dict(), need_encrypt=False)
        except Exception:
            pass

    def load_settings(self):
        if not os.path.exists(self._settings_path()):
            return
        try:
            settings = self._load_rt_settings()
        except Exception:
            return

        profile_ok = bool(settings.profile and os.path.exists(settings.profile))
        if profile_ok:
            self._apply_profile_from_path(settings.profile)

        try:
            self.baudrate_combo.setCurrentText(str(int(settings.baudrate)))
        except (ValueError, TypeError):
            pass

        def to_int(value, default):
            # Address/Length are saved as int, but accept a hand edited hex string (e.g. "0x08000000")
            # and fall back to the default on anything else, the window must still open
            try:
                return int(value, 0) if isinstance(value, str) else int(value)
            except (TypeError, ValueError):
                return default

        if profile_ok:
            if settings.image_dir:
                self.image_line_edit.setText(settings.image_dir)
                self.len_hex_edit.setText("0x0")
            else:
                self.image_line_edit.setText(settings.image)
                self.len_hex_edit.setText(f"0x{to_int(settings.length, 0):X}")
            self.addr_hex_edit.setText(f"0x{to_int(settings.address, 0x08000000):08X}")
        else:
            self.image_line_edit.clear()
            self.addr_hex_edit.setText("0x08000000")
            self.len_hex_edit.setText("0x0")

        # An empty list (the default, or no port found when last closed) means no saved ports:
        # filtering by it would hide every port at startup
        self._saved_ports = settings.port if (isinstance(settings.port, list) and settings.port) else None
        self._port_slot_map = {}
        for port, slot_id in settings.port_slot_map.items():
            try:
                slot_id = int(slot_id)
            except (TypeError, ValueError):
                continue
            if str(port) and slot_id > 0:
                self._port_slot_map[str(port)] = slot_id
        self.detect_layout_button.setVisible(bool(settings.reorder_mode))
        self._detect_layout_column.setVisible(bool(settings.reorder_mode))

        factory_mode = bool(settings.factory_mode)
        self.factory_mode_checkbox.setChecked(factory_mode)
        self._apply_factory_mode(factory_mode)
        self.chip_erase_checkbox.setChecked(bool(settings.chip_erase))
        self.usb_download_checkbox.setChecked(bool(settings.usb_download))

        idx = self.post_process_combo.findData(settings.post_process)
        if idx >= 0:
            self.post_process_combo.setCurrentIndex(idx)

        idx = self.log_level_combo.findData(settings.log_level)
        if idx >= 0:
            self.log_level_combo.setCurrentIndex(idx)
        self.save_log_checkbox.setChecked(bool(settings.save_log))
        self.auto_program_spic_addr_mode_4byte_checkbox.setChecked(
            bool(settings.auto_program_spic_addr_mode_4byte)
        )
        self.auto_switch_to_download_mode_with_dtr_rts_checkbox.setChecked(
            bool(settings.auto_switch_to_download_mode_with_dtr_rts)
        )
        self.auto_reset_device_with_dtr_rts_checkbox.setChecked(
            bool(settings.auto_reset_device_with_dtr_rts)
        )
        self.split_single_image_by_layout_checkbox.setChecked(
            bool(settings.split_single_image_by_layout)
        )
        self.continuous_download_checkbox.setChecked(settings.continuous_download)
        self.jig_start_delay_spin.setValue(int(round(settings.jig_start_delay_in_second * 1000)))
        self.jig_clear_on_press_checkbox.setChecked(settings.jig_clear_result_on_press)
        self._jig_debounce_s = settings.jig_debounce_in_second

        cn_mode = bool(settings.gui_language_zh)
        self.lang_checkbox.setChecked(cn_mode)
        self._toggle_language(cn_mode)

    def _apply_factory_mode(self, enabled):
        configurable = not enabled
        self.profile_line_edit.setEnabled(configurable)
        self.profile_browse_button.setEnabled(configurable)
        self.post_process_combo.setEnabled(configurable)
        self.log_level_combo.setEnabled(configurable)
        self.save_log_checkbox.setEnabled(configurable)
        self.auto_program_spic_addr_mode_4byte_checkbox.setEnabled(configurable)
        self.auto_switch_to_download_mode_with_dtr_rts_checkbox.setEnabled(configurable)
        self.auto_reset_device_with_dtr_rts_checkbox.setEnabled(configurable)
        self.split_single_image_by_layout_checkbox.setEnabled(configurable)
        self.continuous_download_checkbox.setEnabled(configurable)
        self._update_continuous_widgets()
        self.baudrate_combo.setEnabled(configurable)
        self.addr_hex_edit.setEnabled(configurable)
        self.len_hex_edit.setEnabled(configurable)
        self.factory_mode_checkbox.setEnabled(configurable)
        self.chip_erase_checkbox.setEnabled(configurable)
        self.verify_checkbox.setEnabled(configurable)
        self.detect_layout_button.setEnabled(configurable)
        # Lock the whole Layout table in factory mode so operators cannot
        # accidentally change the layout: freeze cell editing and disable the
        # per-row Mandatory / Full Erase checkboxes.
        self.profile_image_table.setEditTriggers(
            QTableWidget.EditTrigger.NoEditTriggers
            if enabled
            else (
                QTableWidget.EditTrigger.DoubleClicked
                | QTableWidget.EditTrigger.EditKeyPressed
                | QTableWidget.EditTrigger.AnyKeyPressed
            )
        )
        for cb in self._layout_mandatory_checkboxes:
            cb.setEnabled(configurable)
        for cb in self._layout_full_erase_checkboxes:
            cb.setEnabled(configurable)
        if enabled:
            self.usb_download_checkbox.setEnabled(False)
        else:
            support_usb = getattr(
                getattr(self, "profile_info", None), "support_usb_download", False
            )
            self.usb_download_checkbox.setEnabled(support_usb)

    def closeEvent(self, event):
        cn_mode = self.lang_checkbox.isChecked()
        if (self._detect_layout_worker is not None
                and self._detect_layout_worker.isRunning()):
            event.ignore()
            QMessageBox.information(
                self,
                "请稍候" if cn_mode else "Please Wait",
                ("正在检测布局，请等待操作完成后再关闭工具。"
                 if cn_mode else
                 "Layout detection is in progress. Please close the tool after it finishes."),
            )
            return

        if self._active_workers or self._running_workers:
            event.ignore()
            if self._jig_session is not None:
                QMessageBox.information(
                    self,
                    "请稍候" if cn_mode else "Please Wait",
                    ("连续烧录进行中，请先点击“停止”，待全部任务结束后再关闭工具。"
                     if cn_mode else
                     "Continuous download is running. Click Stop and close the tool "
                     "after all tasks finish."),
                )
                return
            QMessageBox.information(
                self,
                "请稍候" if cn_mode else "Please Wait",
                ("正在烧录，请等待全部任务完成后再关闭工具。"
                 if cn_mode else
                 "Download is in progress. Please close the tool after all tasks finish."),
            )
            return

        # Persist Layout edits back into the profile file before exiting.
        self._sync_table_to_profile()
        self._write_profile_back()
        self.save_settings()
        event.accept()
