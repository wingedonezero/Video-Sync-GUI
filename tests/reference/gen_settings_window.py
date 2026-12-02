"""Reference for the settings window's layout (src/gui/SettingsLayout.cpp):
the Python app's own options window says which tabs there are, which groups
each has, and which controls, in which order, with which label.

    cd tests/reference && QT_QPA_PLATFORM=offscreen <python with the app's packages> gen_settings_window.py

Writes tests/data/settings_window.json and, from the same, the table the
native window is laid out by (src/gui/settings_layout.inc). The tabs of
python/vsg_qt/options_dialog are built as the window builds them (their
classes and titles are read from ui.py; no settings file is opened and
nothing is written beside the Python app). For every control that holds a
setting (a tab's `widgets`): the setting's name, the tab, the group box it
sits in (the nearest one; none for a control outside every group), the
heading line it stands under inside the group (the nearest line of bold
text above it; none where there is none), its label (a check box's own text, or the text beside it in its form), the kind
of control, a list's choices, a number box's step, decimals and suffix, and
its tooltip. And every button that holds no setting and opens something
(the model manager, the dictionary editor, ...), with the group it is in.

The native window must show the same tabs in the same order, and in each
the same controls in the same order under the same groups: one that has a
native setting as a control that changes it, one that has none yet as a
row that says so.
"""

import json
import os
import re
import sys
from pathlib import Path

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))

from PySide6.QtWidgets import (  # noqa: E402
    QAbstractButton, QApplication, QCheckBox, QComboBox, QDoubleSpinBox, QFormLayout, QGroupBox, QLabel, QLineEdit, QRadioButton, QSpinBox, QWidget)

from vsg_qt.options_dialog import tabs as tabs_module  # noqa: E402


def place_of(widget: QWidget):
    """The form and the row a control is in (the control itself may sit inside a holder that is the form's field)."""
    field = widget
    while field is not None:
        parent = field.parentWidget()
        for form in (parent.findChildren(QFormLayout) if parent is not None else []):
            for row in range(form.rowCount()):
                for role in (QFormLayout.ItemRole.FieldRole, QFormLayout.ItemRole.SpanningRole):
                    item = form.itemAt(row, role)
                    if item is None:
                        continue
                    if item.widget() is field or (item.layout() is not None and item.layout().indexOf(field) >= 0):
                        return form, row
        field = parent
    return None


def label_of(widget: QWidget) -> str:
    if isinstance(widget, QCheckBox) and widget.text():
        return widget.text()
    place = place_of(widget)
    if place is not None:
        beside = place[0].itemAt(place[1], QFormLayout.ItemRole.LabelRole)
        if beside is not None and isinstance(beside.widget(), QLabel):
            return beside.widget().text()
    return ""


def heading_of(widget: QWidget) -> str:
    """The heading a control stands under inside its group: the nearest line of bold text above it."""
    place = place_of(widget)
    if place is None:
        return ""
    form, row = place
    for above in range(row - 1, -1, -1):
        item = form.itemAt(above, QFormLayout.ItemRole.SpanningRole)
        if item is not None and isinstance(item.widget(), QLabel) and re.match(r"\s*<b>", item.widget().text()):
            return re.sub(r"<[^>]+>", "", item.widget().text()).strip()
    return ""


def group_of(widget: QWidget) -> str:
    parent = widget.parentWidget()
    while parent is not None:
        if isinstance(parent, QGroupBox):
            return parent.title()
        parent = parent.parentWidget()
    return ""


def kind_of(widget: QWidget) -> str:
    if isinstance(widget, QCheckBox):
        return "bool"
    if isinstance(widget, QComboBox):
        return "choice"
    if isinstance(widget, QSpinBox):
        return "int"
    if isinstance(widget, QDoubleSpinBox):
        return "number"
    if isinstance(widget, QLineEdit) or widget.findChild(QLineEdit) is not None:
        return "text"
    return type(widget).__name__


def main() -> None:
    app = QApplication.instance() or QApplication([])
    ui = (ROOT / "python" / "vsg_qt" / "options_dialog" / "ui.py").read_text(encoding="utf-8")
    made = dict(re.findall(r"self\.(_\w+_tab) = (\w+)\(", ui))                       # attribute -> class
    titles = re.findall(r'addTab\(_wrap_scroll\(self\.(_\w+_tab)\), "([^"]+)"\)', ui)  # in the window's order
    assert len(titles) == len(made) == 8, (titles, made)
    out = []
    for attribute, title in titles:
        cls = getattr(tabs_module, made[attribute])
        tab = cls(fonts_dir=ROOT / "build" / "reference-work" / "no-fonts") if made[attribute] == "OCRTab" else cls()
        rows = []
        for key, widget in tab.widgets.items():
            box = isinstance(widget, (QSpinBox, QDoubleSpinBox))
            rows.append({"setting": key, "group": group_of(widget), "heading": heading_of(widget), "label": label_of(widget), "kind": kind_of(widget),
                         "choices": [widget.itemText(i) for i in range(widget.count())] if isinstance(widget, QComboBox) else [],
                         # a number box: how far one press of an arrow goes, how many decimals it shows, what stands after the number
                         "step": float(widget.singleStep()) if box else 0.0,
                         "decimals": widget.decimals() if isinstance(widget, QDoubleSpinBox) else 0,
                         "suffix": widget.suffix() if box else "",
                         "range": [float(widget.minimum()), float(widget.maximum())] if box else None,
                         "tooltip": widget.toolTip()})
        # the buttons that hold no setting and open something (not the ones that pick a path)
        keyed = {id(widget) for widget in tab.widgets.values()}
        buttons = [{"text": b.text(), "group": group_of(b), "tooltip": b.toolTip()} for b in tab.findChildren(QAbstractButton)
                   if not isinstance(b, (QCheckBox, QRadioButton)) and id(b) not in keyed and b.text() != "Browse…"]
        out.append({"tab": title, "class": made[attribute], "rows": rows, "buttons": buttons})
    target = ROOT / "tests" / "data" / "settings_window.json"
    target.write_text(json.dumps({"tabs": out}, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"{len(out)} tabs, {sum(len(t['rows']) for t in out)} controls -> {target}")

    # the same as a table the native window is built from (src/gui/SettingsLayout.cpp includes it)
    def text(value: str) -> str:
        return json.dumps(value, ensure_ascii=False)
    head = ["// The Python app's options window: %s, in the", "// window's order. Made by tests/reference/gen_settings_window.py from the",
            "// window itself; not to be edited (run the script again)."]
    lines = [head[0] % "every control that holds a setting", *head[1:],
             "// {tab, group, heading, the Python setting, label, kind, tooltip, a number box's step, decimals and suffix}", ""]
    for tab in out:
        for row in tab["rows"]:
            lines.append("{" + ", ".join(text(v) for v in (tab["tab"], row["group"], row["heading"], row["setting"], row["label"].strip(), row["kind"],
                                                           row["tooltip"])) + f", {row['step']!r}, {row['decimals']}, {text(row['suffix'])}" + "},")
    table = ROOT / "src" / "gui" / "settings_layout.inc"
    table.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"-> {table}")
    lines = [head[0] % "every button that opens something", *head[1:], "// {tab, group, text, tooltip}", ""]
    for tab in out:
        for button in tab["buttons"]:
            lines.append("{" + ", ".join(text(v) for v in (tab["tab"], button["group"], button["text"], button["tooltip"])) + "},")
    table = ROOT / "src" / "gui" / "settings_buttons.inc"
    table.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"-> {table}")
    for t in out:
        unlabelled = [r["setting"] for r in t["rows"] if not r["label"]]
        groups = list(dict.fromkeys(r["group"] for r in t["rows"]))
        print(f"  {t['tab']:22s} {len(t['rows']):3d} controls, groups {groups}; without a label: {unlabelled}")
    del app


if __name__ == "__main__":
    main()
