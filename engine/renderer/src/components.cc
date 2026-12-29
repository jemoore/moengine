#include "moengine/renderer/components.h"

#include <numbers>

namespace moengine {

void RegisterRendererComponents(ComponentRegistry& components) {
  constexpr double kSmallestRange = 0.001;
  constexpr double kHalfPi = std::numbers::pi / 2;
  components.types()
      .Enum<Projection>("Projection")
      .Value("perspective", Projection::kPerspective)
      .Value("orthographic", Projection::kOrthographic);
  components.types()
      .Enum<Tonemapper>("Tonemapper")
      .Value("neutral", Tonemapper::kNeutral)
      .Value("aces", Tonemapper::kAces)
      .Value("none", Tonemapper::kNone);
  components.Component<Camera>("Camera")
      .Doc("Shows the scene, looking along the -Z axis.")
      .Field("projection", &Camera::projection)
      .Field("fov", &Camera::fov)
      .Doc("Vertical angle of a perspective camera.")
      .Range(0.01, 3.1)
      .Unit("rad")
      .Field("ortho_size", &Camera::ortho_size)
      .Doc("Half the visible height of an orthographic camera.")
      .Range(0.001, 1e6)
      .Unit("m")
      .Field("near", &Camera::near_plane)
      .Doc("Nothing closer is visible.")
      .Range(0.001, 1000)
      .Unit("m")
      .Field("exposure", &Camera::exposure)
      .Doc("Each step of 1 doubles the brightness.")
      .Range(-32, 32)
      .Unit("EV")
      .Field("tonemapper", &Camera::tonemapper)
      .Field("priority", &Camera::priority)
      .Doc("The camera with the highest priority is used.");
  components.Component<Environment>("Environment")
      .Doc("Light from all around, and the sky.")
      .Field("hdri", &Environment::hdri)
      .Doc("Without one, a neutral gradient is used.")
      .Asset("environment")
      .Field("rotation", &Environment::rotation)
      .Doc("Around the +Y axis.")
      .Unit("rad")
      .Field("intensity", &Environment::intensity)
      .Range(0, 1e6)
      .Field("sky_visible", &Environment::sky_visible);
  components.Component<MeshRenderer>("MeshRenderer")
      .Doc("Draws a mesh.")
      .Field("mesh", &MeshRenderer::mesh)
      .Asset("mesh")
      .Field("materials", &MeshRenderer::materials)
      .Doc("One for each material slot of the mesh.")
      .Asset("material")
      .Field("visible", &MeshRenderer::visible)
      .Field("cast_shadows", &MeshRenderer::cast_shadows)
      .Field("receive_shadows", &MeshRenderer::receive_shadows);
  components.Component<DirectionalLight>("DirectionalLight")
      .Doc("Light from far away along the -Z axis, such as the sun.")
      .Field("color", &DirectionalLight::color)
      .Range(0, 1)
      .Field("intensity", &DirectionalLight::intensity)
      .Range(0, kMaxLightIntensity)
      .Unit("lx")
      .Field("cast_shadows", &DirectionalLight::cast_shadows);
  components.Component<PointLight>("PointLight")
      .Doc("Shines in all directions.")
      .Field("color", &PointLight::color)
      .Range(0, 1)
      .Field("intensity", &PointLight::intensity)
      .Range(0, kMaxLightIntensity)
      .Unit("cd")
      .Field("range", &PointLight::range)
      .Range(kSmallestRange, kMaxLightRange)
      .Unit("m")
      .Field("cast_shadows", &PointLight::cast_shadows);
  components.Component<SpotLight>("SpotLight")
      .Doc("Shines a cone along the -Z axis.")
      .Field("color", &SpotLight::color)
      .Range(0, 1)
      .Field("intensity", &SpotLight::intensity)
      .Range(0, kMaxLightIntensity)
      .Unit("cd")
      .Field("range", &SpotLight::range)
      .Range(kSmallestRange, kMaxLightRange)
      .Unit("m")
      .Field("inner_angle", &SpotLight::inner_angle)
      .Doc("From the middle to where the light starts to fade.")
      .Range(0, kHalfPi)
      .Unit("rad")
      .Field("outer_angle", &SpotLight::outer_angle)
      .Doc("From the middle to where the light ends.")
      .Range(0, kHalfPi)
      .Unit("rad")
      .Field("cast_shadows", &SpotLight::cast_shadows);
}

}  // namespace moengine
