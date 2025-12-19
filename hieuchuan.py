import numpy as np
import matplotlib.pyplot as plt
from sklearn.linear_model import LinearRegression

# =============================
# DỮ LIỆU BPM (15 MẪU)
# =============================

# BPM chuẩn (tham chiếu)
bpm_ref = np.array([
    72, 74, 70, 68, 71, 69, 76, 78,
    75, 80, 82, 79, 66, 68, 65
])

# BPM đo từ MAX3010x
bpm_raw = np.array([
    78, 81, 76, 75, 79, 77, 84, 88,
    83, 90, 93, 88, 73, 77, 72
])

# =============================
# HỒI QUY TUYẾN TÍNH
# =============================

x = bpm_raw.reshape(-1, 1)
y = bpm_ref

model = LinearRegression()
model.fit(x, y)

a = model.coef_[0]
b = model.intercept_

print("Hệ số hiệu chỉnh:")
print(f"a = {a:.3f}")
print(f"b = {b:.3f}")

# =============================
# CÔNG THỨC CUỐI
# =============================

print(f"\nCông thức hiệu chỉnh:")
print(f"HR_calibrated = {a:.3f} * HR_raw + {b:.3f}")

# =============================
# VẼ ĐƯỜNG HỒI QUY
# =============================

plt.scatter(x, y, label="Dữ liệu đo")

x_line = np.linspace(min(bpm_raw), max(bpm_raw), 100)
y_line = a * x_line + b

plt.plot(x_line, y_line, color="red", label="Đường hồi quy")

plt.xlabel("BPM đo (MAX3010x)")
plt.ylabel("BPM chuẩn")
plt.title("Hồi quy tuyến tính hiệu chuẩn BPM (15 mẫu)")
plt.legend()
plt.grid(True)
plt.show()


