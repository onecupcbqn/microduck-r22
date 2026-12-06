Project-local 3D assets for R15.
All paths use ${KIPRJMOD}/models3d/. Move this folder with the project.
associations.json maps references and footprint variants to models and transforms.
make_geometry.py applies associations before generating board geometry.
project_models.py updates existing outputs using model-only text patches.
Originals: model_update_backup/.
C26/C27: legacy 1210 and current generator 1206 variants have separate models.
SW1: qualified family geometry, not exact vendor-named LBE file.
U4: TI RQQ0011A, 1.0mm height.
Provenance: SOURCE_model_audit.json and ../sources/.
