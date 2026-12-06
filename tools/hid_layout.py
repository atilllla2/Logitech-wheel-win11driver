"""Windows HID parser structures and descriptor-driven input decoding."""
import ctypes as C
from ctypes import wintypes as W


class UsageRange(C.Structure):
    _fields_ = [(name, W.USHORT) for name in (
        'UsageMin', 'UsageMax', 'StringMin', 'StringMax', 'DesignatorMin',
        'DesignatorMax', 'DataIndexMin', 'DataIndexMax')]


class UsageSingle(C.Structure):
    _fields_ = [(name, W.USHORT) for name in (
        'Usage', 'Reserved1', 'StringIndex', 'Reserved2', 'DesignatorIndex',
        'Reserved3', 'DataIndex', 'Reserved4')]


class UsageInfo(C.Union):
    _fields_ = [('Range', UsageRange), ('NotRange', UsageSingle)]


HEADER = [
    ('UsagePage', W.USHORT), ('ReportID', C.c_ubyte), ('IsAlias', C.c_ubyte),
    ('BitField', W.USHORT), ('LinkCollection', W.USHORT),
    ('LinkUsage', W.USHORT), ('LinkUsagePage', W.USHORT),
    ('IsRange', C.c_ubyte), ('IsStringRange', C.c_ubyte),
    ('IsDesignatorRange', C.c_ubyte), ('IsAbsolute', C.c_ubyte),
]


class ValueCaps(C.Structure):
    _fields_ = HEADER + [
        ('HasNull', C.c_ubyte), ('Reserved', C.c_ubyte),
        ('BitSize', W.USHORT), ('ReportCount', W.USHORT),
        ('Reserved2', W.USHORT * 5), ('UnitsExp', W.ULONG), ('Units', W.ULONG),
        ('LogicalMin', W.LONG), ('LogicalMax', W.LONG),
        ('PhysicalMin', W.LONG), ('PhysicalMax', W.LONG), ('UsageInfo', UsageInfo),
    ]


class ButtonCaps(C.Structure):
    # Older API versions reserve the same 40 bytes after IsAbsolute.
    _fields_ = HEADER + [('Reserved', W.ULONG * 10), ('UsageInfo', UsageInfo)]


class Data(C.Structure):
    _fields_ = [('DataIndex', W.USHORT), ('Reserved', W.USHORT), ('RawValue', W.ULONG)]


def describe(cap, kind):
    result = dict(kind=kind, usage_page=cap.UsagePage, report_id=cap.ReportID,
                  link_collection=cap.LinkCollection, absolute=bool(cap.IsAbsolute),
                  alias=bool(cap.IsAlias))
    if cap.IsRange:
        r = cap.UsageInfo.Range
        result.update(usage_min=r.UsageMin, usage_max=r.UsageMax,
                      data_index_min=r.DataIndexMin, data_index_max=r.DataIndexMax)
    else:
        r = cap.UsageInfo.NotRange
        result.update(usage_min=r.Usage, usage_max=r.Usage,
                      data_index_min=r.DataIndex, data_index_max=r.DataIndex)
    if kind == 'value':
        result.update(bit_size=cap.BitSize, report_count=cap.ReportCount,
                      logical_min=cap.LogicalMin, logical_max=cap.LogicalMax,
                      has_null=bool(cap.HasNull))
    return result


def signed_value(raw, bits, logical_min):
    if logical_min < 0 and 0 < bits <= 32:
        raw &= (1 << bits) - 1
        if raw & (1 << (bits - 1)):
            raw -= 1 << bits
    return raw


def summarize(reports):
    """Observed ranges are evidence of movement, not calibrated device limits."""
    summary = {}
    for report in reports:
        for index, value in report.get('data', {}).items():
            entry = summary.setdefault(index, dict(min=value, max=value, changes=0,
                                                   first=value, last=value))
            entry['min'] = min(entry['min'], value)
            entry['max'] = max(entry['max'], value)
            entry['changes'] += value != entry['last']
            entry['last'] = value
    return summary
