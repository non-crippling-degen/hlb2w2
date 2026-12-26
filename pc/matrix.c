// Multiplying a vector in place, as the console's code can: it reads all of the vector before it writes
#include "nitro/fx.h"

void PcMatrix_MultVec43Apart(const VecFx32 *vec, const MtxFx43 *mtx, VecFx32 *dest);

void MTX_MultVec43(const VecFx32 *vec, const MtxFx43 *mtx, VecFx32 *dest) {
    const VecFx32 source = *vec;
    PcMatrix_MultVec43Apart(&source, mtx, dest);
}
