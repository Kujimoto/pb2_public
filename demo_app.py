import os
import sys
import streamlit as st
from streamlit_autorefresh import st_autorefresh
from pathlib import Path
import time
from rpmsg_io import rpmsg_cmd
acc_path = Path("/sys/bus/iio/devices/iio:device1")
axes = {"x": "in_accel_x_raw", "y": "in_accel_y_raw", "z": "in_accel_z_raw"}


def read_acc():
    accs = {}
    with open(acc_path/"in_accel_scale", "rb") as f:
        scale = f.read()
        scale = float(scale)

    for a in axes:
        with open(acc_path/axes[a], "rb") as f:
            acc = f.read()
            print(f"acc_{a}: {acc}")
            accs[a] = float(acc)*scale

    return accs
def norm(acc):
    return (acc + 10.0)/20.0

st.set_page_config(page_title="PB2 monitor", layout="centered")

st_autorefresh(interval=1000, key="tick")
if "freq" not in st.session_state:
    st.session_state.freq = 100000

col1, col2 = st.columns([2, 1])

with col1:
    st.subheader("Accelerometer")
    accs = read_acc()
    st.write(f"x:{accs['x']:3f}"); st.progress(norm(accs["x"]))
    st.write(f"y:{accs['y']:3f}"); st.progress(norm(accs["y"]))
    st.write(f"z:{accs['z']:3f}"); st.progress(norm(accs["z"]))

with col2:
    st.subheader("PRU Pulse Frequency")
   
    b1, b2, b3 = st.columns(3)

    resp = ""
    if b1.button("DOWN"):
        #st.session_state.freq = max(1, st.session_state.freq - int(step))
        resp = rpmsg_cmd("D")
        print(int.from_bytes(resp, byteorder="little", signed=False))
        st.session_state.freq = int.from_bytes(resp, byteorder="little", signed=False)
    if b2.button("UP"):
        resp = rpmsg_cmd("U")
        st.session_state.freq = int.from_bytes(resp, byteorder="little", signed=False)
    st.write(f"UI target freq: {st.session_state.freq} Hz")



st.caption("Accel sysfs path example is documented for TechLab Cape. RPMsg uses remoteproc/virtio and a userspace char device interface.")
