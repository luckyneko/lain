// A scene's instances, read at binding 1 by scene.vert and scene.frag, each drawing pushing its own
// (frame.glsl's push.object). Must match blocks.h's ObjectConstants.

struct Object
{
	mat4 worldFromMesh;
	mat4 normalFromMesh; // the inverse transpose of worldFromMesh's 3x3, so a scaled mesh's normals stay normal
	uint flags;			 // bit 0: the mesh has normals
};

layout(std430, set = 0, binding = 1) readonly buffer Objects
{
	Object objects[];
};
