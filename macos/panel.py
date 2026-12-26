"""LoongArch64 settings panel for the sidebar.

The settings themselves live in the native plugin (macos/src/settings.cpp).
This is only the UI for them, because Binary Ninja's C++ UI API would need a
separate build against the matching Qt for every single version.
"""

import os

from binaryninja import PluginCommand, PluginCommandContext
from binaryninja.settings import Settings
from binaryninjaui import (Sidebar, SidebarContextSensitivity, SidebarWidget, SidebarWidgetLocation,
                           SidebarWidgetType)
from PySide6.QtCore import Qt
from PySide6.QtGui import QImage
from PySide6.QtWidgets import (QCheckBox, QComboBox, QFrame, QHBoxLayout, QLabel, QPushButton, QScrollArea,
                               QVBoxLayout, QWidget)

TITLE = 'LoongArch64'
MERGE_COMMAND = 'LoongArch64\\Merge split functions'
ICON = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'assets', 'sidebar.png')

SECTIONS = (
    ('Disassembly', 'Reanalyze the open file to see changes.', (
        'loongarch64.disassembly.aliases',
        'loongarch64.disassembly.pcrelTargets',
        'loongarch64.disassembly.numericRegisters',
        'loongarch64.disassembly.numberFormat',
    )),
    ('Decompiler', 'Reanalyze the open file to see changes.', (
        'loongarch64.analysis.hideBarriers',
    )),
    ('When opening a file', 'Used for files you open from now on.', (
        'loongarch64.analysis.namePlt',
        'loongarch64.analysis.libcTypes',
        'loongarch64.analysis.mergeSplitFunctions',
    )),
)


def _text(text, bold=False, dim=False):
    label = QLabel(text)
    label.setWordWrap(True)
    if bold:
        font = label.font()
        font.setBold(True)
        label.setFont(font)
    if dim:
        palette = label.palette()
        color = palette.color(label.foregroundRole())
        color.setAlphaF(0.65)
        palette.setColor(label.foregroundRole(), color)
        label.setPalette(palette)
    return label


class SettingsPanel(SidebarWidget):
    def __init__(self, data):
        SidebarWidget.__init__(self, TITLE)
        self.data = data
        self.settings = Settings()
        self.controls = {}

        content = QWidget()
        layout = QVBoxLayout(content)
        layout.setContentsMargins(12, 10, 12, 12)
        layout.setSpacing(6)
        for index, (title, hint, keys) in enumerate(SECTIONS):
            if index:
                layout.addSpacing(12)
            layout.addWidget(_text(title, bold=True))
            layout.addWidget(_text(hint, dim=True))
            for key in keys:
                self._add_setting(layout, key)

        layout.addSpacing(14)
        self.reanalyze = self._button(layout, 'Reanalyze file', self._reanalyze)
        self.merge = self._button(layout, 'Merge split functions now', self._merge)
        self._button(layout, 'Reset to defaults', self._reset)
        layout.addStretch()

        scroll = QScrollArea()
        scroll.setWidgetResizable(True)
        scroll.setFrameShape(QFrame.NoFrame)
        scroll.setHorizontalScrollBarPolicy(Qt.ScrollBarAlwaysOff)
        scroll.setWidget(content)
        outer = QVBoxLayout(self)
        outer.setContentsMargins(0, 0, 0, 0)
        outer.addWidget(scroll)
        self._refresh()

    def _button(self, layout, text, action):
        button = QPushButton(text)
        button.clicked.connect(lambda _checked=False: action())
        layout.addWidget(button)
        return button

    def _add_setting(self, layout, key):
        title = self.settings.query_property_string(key, 'title')
        tooltip = self.settings.query_property_string(key, 'description')
        if self.settings.query_property_string(key, 'type') == 'string':
            control = QComboBox()
            control.addItems(self.settings.query_property_string_list(key, 'enum'))
            control.currentTextChanged.connect(lambda value, key=key: self.settings.set_string(key, value))
            row = QHBoxLayout()
            row.addWidget(QLabel(title))
            row.addStretch()
            row.addWidget(control)
            layout.addLayout(row)
        else:
            control = QCheckBox(title)
            control.toggled.connect(lambda value, key=key: self.settings.set_bool(key, value))
            layout.addWidget(control)
        control.setToolTip(tooltip)
        self.controls[key] = control

    def _refresh(self):
        for key, control in self.controls.items():
            control.blockSignals(True)
            if isinstance(control, QComboBox):
                control.setCurrentText(self.settings.get_string(key))
            else:
                control.setChecked(self.settings.get_bool(key))
            control.blockSignals(False)
        is_la64 = self.data is not None and self.data.arch is not None and self.data.arch.name == TITLE
        self.reanalyze.setEnabled(is_la64)
        self.merge.setEnabled(is_la64)

    def _reanalyze(self):
        if self.data is not None:
            self.data.reanalyze()

    def _merge(self):
        if self.data is None:
            return
        context = PluginCommandContext(self.data)
        command = PluginCommand.get_valid_list(context).get(MERGE_COMMAND)
        if command is not None:
            command.execute(context)

    def _reset(self):
        for key in self.controls:
            self.settings.reset(key)
        self._refresh()

    def showEvent(self, event):
        # The same settings can also be changed in Binary Ninja's settings view
        self._refresh()
        SidebarWidget.showEvent(self, event)

    def notifyViewChanged(self, view_frame):
        view = view_frame.getCurrentViewInterface() if view_frame is not None else None
        self.data = view.getData() if view is not None else None
        self._refresh()


class SettingsPanelType(SidebarWidgetType):
    def __init__(self):
        SidebarWidgetType.__init__(self, QImage(ICON), TITLE)

    def createWidget(self, frame, data):
        return SettingsPanel(data)

    def defaultLocation(self):
        return SidebarWidgetLocation.RightContent

    def contextSensitivity(self):
        return SidebarContextSensitivity.SelfManagedSidebarContext


def register():
    if Settings().contains(SECTIONS[0][2][0]):
        Sidebar.addSidebarWidgetType(SettingsPanelType())
