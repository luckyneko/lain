#include "lain/camera/serialize/cameramodel.h"

#include <lain/data/versioned.h>

#include <utility>

namespace lain::camera
{
	data::Value cameraModelToValue(const CameraModel& model)
	{
		return data::versionedDocument(kCameraModelDocumentVersion, data::toValue(model.parameters()));
	}

	data::StrictRead<CameraModel> cameraModelFromValue(const data::Value& document)
	{
		data::StrictRead<CameraModelParameters> parameters =
			data::readStrictly<CameraModelParameters>(document, "camera-model", kCameraModelDocumentVersion);
		if (!parameters.value)
			return {std::nullopt, std::move(parameters.problems)};

		data::StrictRead<CameraModel> result;
		ModelResult created = CameraModel::create(*parameters.value);
		for (const ModelDiagnostic& diagnostic : created.diagnostics)
			result.problems.push_back(diagnostic.detail);
		result.value = std::move(created.model);
		return result;
	}
} // namespace lain::camera
