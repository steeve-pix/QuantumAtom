#include "math/QuantumSimulation.h"
#include <algorithm>
#include <cmath>

#ifndef PI
#define PI 3.14159265358979323846f
#endif

// Computes P_l^m(x), the associated Legendre polynomial used by the angular
// part of the spherical harmonic. The iterative recurrence avoids recursion and
// keeps the cost predictable for high angular momentum states.
float QuantumSimulation::associatedLegendre(int l, int m, float x) {
    x = std::clamp(x, -1.0f, 1.0f);
    int absM = std::abs(m);
    if (absM > l) return 0.0f;

    // Start with P_m^m. The sqrt term is sin(theta) when x = cos(theta).
    float pmm = 1.0f;
    if (absM > 0) {
        float somx2 = sqrtf(std::max(0.0f, (1.0f - x) * (1.0f + x)));
        float fact = 1.0f;
        for (int i = 1; i <= absM; i++) {
            pmm *= -fact * somx2;
            fact += 2.0f;
        }
    }
    if (l == absM) return pmm;

    // Bootstrap P_{m+1}^m, then climb to P_l^m with the standard recurrence.
    float pmmp1 = x * (2.0f * static_cast<float>(absM) + 1.0f) * pmm;
    if (l == absM + 1) return pmmp1;

    float pll = 0.0f;
    for (int ll = absM + 2; ll <= l; ll++) {
        auto f_ll = static_cast<float>(ll);
        pll = (x * (2.0f * f_ll - 1.0f) * pmmp1 - (f_ll + static_cast<float>(absM) - 1.0f) * pmm) / (
                  f_ll - static_cast<float>(absM));
        pmm = pmmp1;
        pmmp1 = pll;
    }
    return pmmp1;
}

// Computes L_k^alpha(x), the associated Laguerre polynomial in the radial
// hydrogen wavefunction. k = n-l-1 grows with n, so this is deliberately
// iterative and allocation-free.
float QuantumSimulation::associatedLaguerre(int k, int alpha, float x) {
    auto f_alpha = static_cast<float>(alpha);
    if (k == 0) return 1.0f;
    if (k == 1) return 1.0f + f_alpha - x;

    float L0 = 1.0f;
    float L1 = 1.0f + f_alpha - x;
    float L2 = 0.0f;

    for (int j = 2; j <= k; j++) {
        auto f_j = static_cast<float>(j);
        L2 = ((2.0f * f_j - 1.0f + f_alpha - x) * L1 - (f_j - 1.0f + f_alpha) * L0) / f_j;
        L0 = L1;
        L1 = L2;
    }
    return L2;
}

// Polar part of Y_l^m, using the Condon–Shortley phase in P_l^|m|.
float QuantumSimulation::sphericalHarmonicMeridian(int l, int m, float theta) {
    int absM = std::abs(m);
    float Plm = associatedLegendre(l, absM, cosf(theta));

    // Factorial normalization uses log-gamma to avoid overflow in
    // intermediate factorial terms.
    float logNumFact = lgammaf(static_cast<float>(l - absM + 1));
    float logDenFact = lgammaf(static_cast<float>(l + absM + 1));

    float logNormSq = logf(2.0f * static_cast<float>(l) + 1.0f) - logf(4.0f * PI) + logNumFact - logDenFact;
    return expf(0.5f * logNormSq) * Plm;
}

// Entry point for probability density calculations based on quantum numbers.
// Returns |R_nl(r) * Y_l^m(theta, phi)|^2 in scaled visualization units.
float QuantumSimulation::computeProbability(float r, float theta, float phi, const QuantumState &state) {
    if (!std::isfinite(phi)) return 0.0f;
    // The complex azimuthal factor has unit magnitude.
    const float amplitude = computeMeridianAmplitude(r, theta, state);
    return amplitude * amplitude;
}

float QuantumSimulation::computeMeridianAmplitude(float r, float theta, const QuantumState &state) {
    if (!state.isValid() || r < 0.0f || !std::isfinite(r) || !std::isfinite(theta)) {
        return 0.0f;
    }

    // The Bohr radius is scaled up from physical units so orbitals occupy a
    // visually useful range in the OpenGL scene.
    float a0 = 4.0f;
    auto n_f = static_cast<float>(state.n);
    float rho = (2.0f * r) / (static_cast<float>(state.n) * a0);

    // Hydrogen radial terms use L_{n-l-1}^{2l+1}(rho).
    int k = state.n - state.l - 1;
    int alpha = 2 * state.l + 1;

    // Normalize the radial component in log space to avoid overflow/underflow
    // from factorial ratios.
    float logCubeScale = 3.0f * logf(2.0f / (n_f * a0));
    float logTopFact = lgammaf(static_cast<float>(state.n - state.l));
    float logBottomFact = lgammaf(static_cast<float>(state.n + state.l + 1));

    float logRadNormSq = logCubeScale - logf(2.0f * n_f) + logTopFact - logBottomFact;
    float radNorm = expf(0.5f * logRadNormSq);

    // R_nl(r) = N * exp(-rho/2) * rho^l * L_k^alpha(rho).
    float radial = radNorm * expf(-rho / 2.0f) * powf(rho, static_cast<float>(state.l)) *
                   associatedLaguerre(k, alpha, rho);

    return radial * sphericalHarmonicMeridian(state.l, state.m, theta);
}
