import numpy as np
import matplotlib.pyplot as plt
from scipy.interpolate import CubicSpline

# 1. Your data arrays (must be the same length; x should be sorted for spline interpolation)
x = np.array([1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13])
y = np.array([8, 11, 15, 20, 27, 36, 48, 64, 85, 114, 152, 203, 255])

# 2. Generate dense x-values for smooth plotting
x_smooth = np.linspace(x.min(), x.max(), 300)

# Option A: Exact Interpolation (Cubic Spline — passes through every point)
spline_func = CubicSpline(x, y)
y_spline = spline_func(x_smooth)

# Option B: Polynomial Curve Fit (approximates the trend with an explicit equation)
degree = 3  # Adjust degree (1 = linear, 2 = quadratic, 3 = cubic, etc.)
coeffs = np.polyfit(x, y, degree)
poly_func = np.poly1d(coeffs)
y_poly = poly_func(x_smooth)

print("Polynomial fitting function:")
print(poly_func)

# Example: evaluate both functions at a new x-value
x_test = 2.5
print(f"\nAt x = {x_test}:")
print(f"  Spline value: {spline_func(x_test):.4f}")
print(f"  Poly value:   {poly_func(x_test):.4f}")

# 3. Plot the data and fitting curves
plt.figure(figsize=(8, 5))
plt.scatter(x, y, color='black', zorder=5, label='Data points')
plt.plot(x_smooth, y_spline, color='blue', label='Cubic Spline (exact interpolation)')
plt.plot(x_smooth, y_poly, color='red', linestyle='--', label=f'Polynomial fit (deg {degree})')

plt.xlabel('X Axis')
plt.ylabel('Y Axis')
plt.title('Data Interpolation & Curve Fitting')
plt.legend()
plt.grid(True)
plt.tight_layout()
plt.show()