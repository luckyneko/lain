// The numbers that the host and the shaders must agree on. C++ reads this file too (blocks.h), so each is
// written once: only what means the same in both languages belongs here.

// The faces of a ray table's cube, by camera::CubeFace's own values (modelrays.cpp checks that they are).
const int kFront = 0;
const int kRight = 1;
const int kLeft = 2;
const int kDown = 3;
const int kUp = 4;

// The camera pixels a side that one workgroup of remap.comp adds to.
const int kGroupSide = 8;

// An Object's flags: its mesh has normals.
const int kHasNormals = 1;
