#pragma once

#include <algorithm>
#include <cmath>

namespace jadeLib
{
	// Weighted least-squares fit of a symmetric (linear phase) FIR to a magnitude response:
	//   H(f) = h[0] + 2 * sum h[k] cos(2 pi f k / fs)  ~=  target(f)   over 0 .. 0.497 fs
	// _out receives h[0 .. _half], the centre tap and one side. For analog output stages whose
	// corner sits near half the sample rate, where a bilinear section is far off the analog curve.
	template <typename TargetFn, typename WeightFn, typename Out>
	void fitSymmetricFir(const double _fs, const int _half, TargetFn&& _target, WeightFn&& _weight, Out* _out)
	{
		constexpr int kMax = 24;
		constexpr double kPi = 3.14159265358979323846;
		const int n = _half + 1;
		double ata[kMax + 1][kMax + 1] = {};
		double atb[kMax + 1] = {};
		const double fMax = 0.497 * _fs;
		for (int i = 0; i <= 200; ++i)
		{
			const double f = fMax * i / 200.0;
			const double t = _target(f), wgt = _weight(f);
			double basis[kMax + 1];
			basis[0] = 1.0;
			for (int k = 1; k < n; ++k)
				basis[k] = 2.0 * std::cos(2.0 * kPi * f * k / _fs);
			for (int r = 0; r < n; ++r)
			{
				for (int c = 0; c < n; ++c)
					ata[r][c] += wgt * basis[r] * basis[c];
				atb[r] += wgt * basis[r] * t;
			}
		}
		for (int col = 0; col < n; ++col)
		{
			int piv = col;
			for (int r = col + 1; r < n; ++r)
				if (std::fabs(ata[r][col]) > std::fabs(ata[piv][col])) piv = r;
			for (int c = 0; c < n; ++c) std::swap(ata[col][c], ata[piv][c]);
			std::swap(atb[col], atb[piv]);
			for (int r = col + 1; r < n; ++r)
			{
				const double m = ata[r][col] / ata[col][col];
				for (int c = col; c < n; ++c) ata[r][c] -= m * ata[col][c];
				atb[r] -= m * atb[col];
			}
		}
		double coef[kMax + 1];
		for (int r = n - 1; r >= 0; --r)
		{
			double acc = atb[r];
			for (int c = r + 1; c < n; ++c) acc -= ata[r][c] * coef[c];
			coef[r] = acc / ata[r][r];
		}
		for (int k = 0; k <= _half; ++k) _out[k] = static_cast<Out>(coef[k]);
	}
}
