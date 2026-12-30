from gnuradio import blocks, dtv, gr
import numpy as np


def compare(rate, angles):
    frame = angles.reshape(-1, 8190)
    assert len(frame) > 0 and np.all(frame[:, :90] == frame[0, :90])
    graph = gr.top_block()
    code = getattr(dtv, "C" + rate.replace("/", "_"))
    physical = dtv.dvbs2_physical_cc(dtv.FECFRAME_SHORT, code, dtv.MOD_QPSK, dtv.PILOTS_OFF, 0)
    source = blocks.vector_source_c(np.exp(0.5j * np.pi * frame[0, 90:]))
    sink = blocks.vector_sink_c()
    graph.connect(source, physical, sink)
    graph.run()
    # GNU Radio 在相邻符号之间插入零样本。
    symbols = np.asarray(sink.data())
    header = symbols[symbols != 0][:90]
    expected = np.exp(0.5j * np.pi * (frame[0, :90] + 0.5))
    diff = np.count_nonzero(np.abs(header - expected) > 1e-5)
    print(rate, "PLHEADER mismatches", diff)
    assert diff == 0
