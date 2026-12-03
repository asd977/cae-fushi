#ifndef PUBLICCONSTANT_H
#define PUBLICCONSTANT_H

namespace PublicConstants
{

// =======================================================
// Event：发给 EventManager 的“事件名”（通知/状态变化/请求数据）
// =======================================================

// --- App lifecycle ---
constexpr char kEventLoadComplete[] = "load_complete";
constexpr char kEventQuitApp[] = "quit_app";
constexpr char kEventUiThemeChanged[] = "ui_theme_changed";
constexpr char kEventProjectTreeSelectionChanged[] = "project_tree_selection_changed";
constexpr char kEventMeshUiStateChanged[] = "mesh_ui_state_changed";
constexpr char kEventProjectLengthUnitChanged[] = "project_length_unit_changed";

// --- Notify / Broadcast (几何、网格等状态通知) ---
constexpr char kUpdateGeomPointIndex[] = "update_geom_point_index";
constexpr char kUpdateGeomLineIndex[] = "update_geom_line_index";
constexpr char kUpdateGeomFaceIndex[] = "update_geom_face_index";
constexpr char kUpdateGeomSolidIndex[] = "update_geom_solid_index";
constexpr char kShowGeomSolidModel[] = "show_geom_solid_model";

// --- Request / Command-like event (一般带 data) ---
constexpr char kSetGeomSelectType[] = "set_geom_select_type";
constexpr char kGetGridNodeIndex[] = "get_grid_node_index";            // 获取网格节点集合
constexpr char kClearColorByGeomIndex[] = "clear_color_by_geom_index"; // 清除指定索引颜色

// =======================================================
// Action：用户点击/命令触发的“动作名”（通常由 UI QAction 触发）
// =======================================================

// --- Project / 工程 ---
constexpr char kActionNewProject[] = "new_project";
constexpr char kActionOpenProject[] = "open_project";
constexpr char kActionSaveProject[] = "save_project";
constexpr char kActionEXitProject[] = "exit_project";
constexpr char kActionExportCurrentDatabase[] = "export_current_database";

// --- PostProcess / 后处理 ---
constexpr char kActionPostProcessOccBoolean[] = "new_occboolen";
constexpr char kActionPostProcessNephogram[] = "new_nephogram";
constexpr char kActionPostProcessVector[] = "new_vector";
constexpr char kActionPostProcessSection[] = "new_section";
constexpr char kActionPostProcessDice[] = "new_dice";
constexpr char kActionPostProcessIsosurface[] = "new_isosurface";
constexpr char kActionPostProcessIsosurfaceSegmentation[] = "new_isosurfaceseg";
constexpr char kActionPostProcessXyPlot[] = "new_xyplot";
constexpr char kActionPostProcessAnimation[] = "new_animation";
constexpr char kActionPostProcessPickPhysical[] = "new_pickphysical";
constexpr char kActionPostProcessDerivative[] = "new_derivative";
constexpr char kActionPostProcessDataExport[] = "new_dataexp";
constexpr char kActionPostProcessContourReader[] = "new_contour_reader";
constexpr char kActionPostProcessResultArrange[] = "new_result_arrange";
constexpr char kActionPostProcessResultRuleConfig[] = "post_result_rule_config";

// --- Surrogate Model / 代理模型 ---
constexpr char kActionSurrogateModelLatin[] = "new_LatinHypercubeSampling";
constexpr char kActionSurrogateModelOrthogonal[] = "new_OrthogonalSampling";
constexpr char kActionSurrogateModelDnn[] = "new_DNNModel";
constexpr char kActionSurrogateModelPod[] = "new_PODModel";
constexpr char kActionSurrogateModelDataEvaluation[] = "new_data_evaluation";

// --- Custom Param / 自定义参数（如果你 UI 有对应按钮） ---
constexpr char kActionCustomParam[] = "custom_param";
constexpr char kActionCustomFunction[] = "custom_function";

// =========================
// Preprocess / 几何
// =========================

// --- 导入导出（菜单仍在用） ---
constexpr char kActionPreprocessImportGeometry[] = "new_importGeom";
constexpr char kActionPreprocessExportGeometry[] = "new_exportGeom";

// --- 基本体3D ---
constexpr char kActionPreprocessBox[] = "new_box";
constexpr char kActionPreprocessSphere[] = "new_sphere";
constexpr char kActionPreprocessCone[] = "new_cone";
constexpr char kActionPreprocessTorus[] = "new_torus";
constexpr char kActionPreprocessCylinder[] = "new_cylinder";

// --- 基本体2D  ---
constexpr char kActionGeomCreatePlanarRect[] = "geom_planar_rect";
constexpr char kActionGeomCreatePlanarCircle[] = "geom_planar_circle";
constexpr char kActionGeomCreateEllipse[] = "geom_planar_ellipse";
constexpr char kActionGeomCreatePlanarPolygon[] = "geom_planar_polygon";

// --- 布尔 ---
constexpr char kActionGeomFuse[] = "geom_boolean_fuse";
constexpr char kActionGeomUnion[] = "geom_boolean_union";
constexpr char kActionGeomCut[] = "geom_boolean_cut";
constexpr char kActionGeomCommon[] = "geom_boolean_common";

// --- 特征 Feature（菜单 actExtrude/Revolve/Thicken/Shell 用的） ---
constexpr char kActionGeomAddExtrude[] = "geom_feature_extrude";
constexpr char kActionGeomAddRevolve[] = "geom_feature_revolve";
constexpr char kActionGeomAddLoft[] = "geom_feature_loft";
constexpr char kActionGeomAddSweep[] = "geom_feature_sweep";
constexpr char kActionGeomAddCutExtrude[] = "geom_feature_cut_extrude";
constexpr char kActionGeomAddThicken[] = "geom_feature_thicken";
constexpr char kActionGeomAddShell[] = "geom_feature_shell";

// --- 修改 Modify（菜单 actEdgeBlend/Offset/Split 用的） ---
constexpr char kActionGeomAddEdgeBlend[] = "geom_modify_edgeblend";
constexpr char kActionGeomAddOffset[] = "geom_modify_offset";
constexpr char kActionGeomAddSplit[] = "geom_modify_split";
constexpr char kActionGeomAddChamfer[] = "geom_modify_chamfer";
constexpr char kActionGeomAddFillet[] = "geom_modify_fillet";

// --- 变换 Transform（菜单 actTransform/Mirror/Pattern 用的） ---
constexpr char kActionGeomAddTransform[] = "geom_transform";
constexpr char kActionGeomAddMirror[] = "geom_mirror";
constexpr char kActionGeomAddProject[] = "geom_project";
constexpr char kActionGeomAddPattern[] = "geom_pattern";
constexpr char kActionGeomSingleChannel[] = "geom_single_channel";
constexpr char kActionGeomChannelArray[] = "geom_channel_array";
constexpr char kActionGeomCoreThermalDomain[] = "geom_core_thermal_domain";
constexpr char kActionGeomFuelBundle[] = "geom_fuel_bundle";
constexpr char kActionGeomUndo[] = "geom_undo";
constexpr char kActionGeomRedo[] = "geom_redo";
constexpr char kActionGeomCheckRepair[] = "geom_check_repair";
constexpr char kActionGeomMeasure[] = "geom_measure";

// --- 草图 Sketch ---
constexpr char kActionGeomSketch2D[] = "geom_sketch_2d";
constexpr char kActionSketchEnterEdit[] = "sketch_enter_edit";
constexpr char kActionSketchExitEdit[] = "sketch_exit_edit";
constexpr char kActionSketchToolLine[] = "sketch_tool_line";
constexpr char kActionSketchToolPolygon[] = "sketch_tool_polygon";
constexpr char kActionSketchToolPoint[] = "sketch_tool_point";
constexpr char kActionSketchToolRectangle[] = "sketch_tool_rectangle";
constexpr char kActionSketchToolCircle[] = "sketch_tool_circle";
constexpr char kActionSketchToolArc[] = "sketch_tool_arc";
constexpr char kActionSketchToolSpline[] = "sketch_tool_spline";
constexpr char kActionSketchConstraintCoincident[] = "sketch_constraint_coincident";
constexpr char kActionSketchConstraintHorizontal[] = "sketch_constraint_horizontal";
constexpr char kActionSketchConstraintVertical[] = "sketch_constraint_vertical";
constexpr char kActionSketchConstraintFixed[] = "sketch_constraint_fixed";
constexpr char kActionSketchConstraintEqual[] = "sketch_constraint_equal";
constexpr char kActionSketchSolve[] = "sketch_solve";
constexpr char kActionSketchGenerate[] = "sketch_generate";

// ---- Project / 文件 ----
// constexpr char kActionProjectOpen[]            = "proj_open";
// constexpr char kActionProjectSave[]            = "proj_save";
// constexpr char kActionProjectExportCurDB[]     = "proj_export_cur_db";
// constexpr char kActionProjectExit[]            = "proj_exit";

// ---- Preprocess / 网格 ----
constexpr char kActionPreprocessImportGrid[] = "grid_import";
constexpr char kActionPreprocessExportGrid[] = "grid_export";
constexpr char kActionPreprocessClearGrid[] = "grid_clear";

constexpr char kActionPreprocessMeshGlobal[] = "grid_mesh_global"; // 网格设置（保留旧事件值兼容）
constexpr char kActionPreprocessMeshSingle[] = "grid_mesh_single"; // 旧单体/局部预览事件，仅兼容历史调用；正式 UI 不再展示
constexpr char kActionPreprocessMeshPartition[] = "grid_mesh_partition"; // SMESH / OCC 分块
constexpr char kActionPreprocessMeshMixed[] = "grid_mesh_mixed"; // 旧混合网格事件，仅兼容历史调用
constexpr char kActionPreprocessMeshSweep[] = "grid_mesh_sweep"; // 添加/编辑扫掠方法
constexpr char kActionPreprocessMeshRegion[] = "grid_mesh_region"; // 新增区域四面体 SubMesh
constexpr char kActionPreprocessMeshGenerate[] = "grid_mesh_generate_active"; // 生成当前正式网格

constexpr char kActionPreprocessCtrlVolume[] = "grid_ctrl_volume";   // 体控制
constexpr char kActionPreprocessCtrlSurface[] = "grid_ctrl_surface"; // 面控制
constexpr char kActionPreprocessCtrlEdge[] = "mesh_ctrl_edge";       // 边控制
constexpr char kActionPreprocessBoundaryLayer[] = "mesh_boundary_layer"; // 边界层控制（独立入口）
constexpr char kActionPreprocessMeshEdit[] = "mesh_ctrl_edit";       // 显示控制
constexpr char kActionPreprocessQualityStd[] = "grid_quality_std";   // 网格质量标准

// --- Boundary / 边界条件 ---
constexpr char kActionBoundarySolid[] = "boundary_solid";
constexpr char kActionBoundaryFace[] = "boundary_face";
constexpr char kActionBoundaryLine[] = "boundary_line";
constexpr char kActionBoundaryPoint[] = "boundary_point";

// --- PhysicalField / 约束与荷载 ---
constexpr char kActionPhysicalDisplacementConstraint[] = "physical_displacement_constraint";
constexpr char kActionPhysicalGeoStressPoint[] = "physical_geo_stress_point";
constexpr char kActionPhysicalGeoStressFitFace[] = "physical_geo_stress_fit_face";
constexpr char kActionPhysicalBodyForce[] = "physical_body_force";
constexpr char kActionPhysicalConcentratedForce[] = "physical_concentrated_force";
constexpr char kActionPhysicalLinearForce[] = "physical_linear_force";
constexpr char kActionPhysicalSurfaceForce[] = "physical_surface_force";
constexpr char kActionPhysicalTemperatureLoad[] = "physical_temperature_load";
constexpr char kActionPhysicalBeamLoad[] = "physical_beam_load";
constexpr char kActionPhysicalSeismicAndAddedMass[] = "physical_seismic_and_added_mass";

// --- OpenFOAM ---
constexpr char kActionOpenFoamVelocityInlet[] = "openfoam_velocity_inlet";
constexpr char kActionOpenFoamMovingWall[] = "openfoam_moving_wall";
constexpr char kActionOpenFoamFixedWall[] = "openfoam_fixed_wall";
constexpr char kActionOpenFoamPressureOutlet[] = "openfoam_pressure_outlet";
constexpr char kActionOpenFoamSolver[] = "openfoam_solver";

// ThorSwan case setup and solver-control actions handled by Ext_CaseSetup.
constexpr char kActionExtThorNewCase[] = "ext_thor_new_case";
// Separate creation command; old action remains case settings for compatibility.
constexpr char kActionExtThorCreateCase[] = "ext_thor_create_case";
// Host -> extension: imported Case is in an activated project and ready to restore.
constexpr char kEventThorCaseImportReady[] = "thor_case_import_ready";
constexpr char kActionExtThorMaterialSetup[] = "ext_thor_material_setup";
// 主程序分析 Ribbon 的分区直达入口；由 Ext_CaseSetup 统一管理实际案例设置。
constexpr char kActionExtThorPhysicsSetup[] = "ext_thor_physics_setup";
constexpr char kActionExtThorBoundarySetup[] = "ext_thor_boundary_setup";
constexpr char kActionExtThorNumericsSetup[] = "ext_thor_numerics_setup";
constexpr char kActionExtThorOpenCase[] = "ext_thor_open_case";
// Global case entry: ProjectManager decides whether a CAE project must be created first.
constexpr char kActionImportThorCase[] = "import_thor_case";
constexpr char kEventRibbonCategoryNavigate[] = "ribbon_category_navigate";
constexpr char kActionExtThorExampleLibrary[] = "ext_thor_example_library";
constexpr char kActionExtThorRunCase[] = "ext_thor_run_case";
constexpr char kActionExtThorStopCase[] = "ext_thor_stop_case";
constexpr char kActionExtThorShowCloud[] = "ext_thor_show_cloud";
constexpr char kActionExtThorShowVectors[] = "ext_thor_show_vectors";

// --- Corrosion / 电化学腐蚀仿真 ---
constexpr char kActionCorrosionMaterialManage[] = "corrosion_material_manage";
constexpr char kActionCorrosionMaterialLibrary[] = "corrosion_material_library";
constexpr char kActionCorrosionNewMetal[] = "corrosion_material_new_metal";
constexpr char kActionCorrosionNewElectrolyte[] = "corrosion_material_new_electrolyte";
constexpr char kActionCorrosionNewThinFilm[] = "corrosion_material_new_thinfilm";
constexpr char kActionCorrosionImportPolarization[] = "corrosion_material_import_polarization";
constexpr char kActionCorrosionPhysicsSetup[] = "corrosion_physics_setup";
constexpr char kActionCorrosionBoundarySetup[] = "corrosion_boundary_setup";
constexpr char kActionCorrosionAddBcElectrode[] = "action.corrosion.add_bc_electrode";
constexpr char kActionCorrosionAddBcGround[] = "action.corrosion.add_bc_ground";
constexpr char kActionCorrosionAddBcPotential[] = "action.corrosion.add_bc_potential";
constexpr char kActionCorrosionAddBcImpressedCurrent[] = "action.corrosion.add_bc_impressed_current";
constexpr char kActionCorrosionAddBcInsulation[] = "action.corrosion.add_bc_insulation";
constexpr char kActionCorrosionSolverSetup[] = "corrosion_solver_setup";
constexpr char kActionCorrosionRunSolve[] = "corrosion_solver_run";
constexpr char kActionCorrosionStopSolve[] = "corrosion_solver_stop";
constexpr char kActionCorrosionShowCloud[] = "corrosion_post_cloud";
constexpr char kActionCorrosionShowVectors[] = "corrosion_post_vectors";
constexpr char kEventCorrosionMaterialsChanged[] = "corrosion.materials.changed";
constexpr char kEventCorrosionPhysicsChanged[] = "corrosion.physics.changed";
constexpr char kEventCorrosionSolverFinished[] = "corrosion.solver.finished";

// --- View / 显示（你补齐的动作） ---
constexpr char kActionViewPosX[] = "view_pos_x";
constexpr char kActionViewNegX[] = "view_neg_x";
constexpr char kActionViewPosY[] = "view_pos_y";
constexpr char kActionViewNegY[] = "view_neg_y";
constexpr char kActionViewPosZ[] = "view_pos_z";
constexpr char kActionViewNegZ[] = "view_neg_z";
constexpr char kActionViewResetCamera[] = "view_reset_camera";
constexpr char kActionViewResetLayout[] = "view_reset_layout";
constexpr char kActionViewToggleStaff[] = "view_toggle_staff";
constexpr char kActionViewToggleLight[] = "view_toggle_light";
constexpr char kActionViewSetTransparency[] = "view_set_transparency";
constexpr char kActionViewSetTheme[] = "view_set_theme";

// =======================================================
// Page：页面/节点的“页面ID”（工程树/属性面板切换用）
// =======================================================

// --- PostProcess pages ---
constexpr char kPagePostProcessNephogram[] = "nephogram";
constexpr char kPagePostProcessVector[] = "vector";
constexpr char kPagePostProcessSlice[] = "slice";
constexpr char kPagePostProcessBlock[] = "block";
constexpr char kPagePostProcessIsosurface[] = "isosurface";
constexpr char kPagePostProcessIsosurfaceSegmentation[] = "isosurfaceseg";
constexpr char kPagePostProcessAnimation[] = "animation";
constexpr char kPagePostProcessDerivative[] = "derivative";
constexpr char kPagePostProcessCurve[] = "curve";
constexpr char kPagePostProcessContourReader[] = "contour_reader";
constexpr char kPagePostProcessOccBoolean[] = "occboolen";
constexpr char kPagePostProcessResultArrange[] = "result_arrange";

// --- PreProcess pages ---
constexpr char kPagePreprocessImportGeometry[] = "importGeom";
constexpr char kPagePreprocessImportGrid[] = "import_grid";

constexpr char kPagePreprocessCircle[] = "circle";
constexpr char kPagePreprocessSquare[] = "square";
constexpr char kPagePreprocessEllipse[] = "ellipse";
constexpr char kPagePreprocessRectangle[] = "rectangle";
constexpr char kPagePreprocessPolygon[] = "polygon";
constexpr char kPagePreprocessPoint[] = "point";

constexpr char kPagePreprocessArc[] = "arc";
constexpr char kPagePreprocessLine[] = "line";
constexpr char kPagePreprocessInterCurve[] = "inter";
constexpr char kPagePreprocessParametricCurve[] = "param";
constexpr char kPagePreprocessBezier2d[] = "bezier2d";
constexpr char kPagePreprocessBezier3d[] = "bezier3d";
constexpr char kPagePreprocessParabola[] = "parabola";
constexpr char kPagePreprocessHyperbola[] = "hyper";

constexpr char kPagePreprocessBox[] = "box";
constexpr char kPagePreprocessSphere[] = "sphere";
constexpr char kPagePreprocessCone[] = "cone";
constexpr char kPagePreprocessCylinder[] = "cylinder";
constexpr char kPagePreprocessTorus[] = "torus";
constexpr char kPagePreprocessHelix[] = "helix";

constexpr char kPageGeomExtrude[] = "extrude";
constexpr char kPageGeomRevolve[] = "revolve";
constexpr char kPageGeomLoft[] = "loft";
constexpr char kPageGeomSweep[] = "sweep";
constexpr char kPageGeomPattern[] = "pattern";
constexpr char kPageGeomSingleChannel[] = "single_channel";
constexpr char kPageGeomChannelArray[] = "channel_array";
constexpr char kPageGeomCoreThermalDomain[] = "core_thermal_domain";
constexpr char kPageGeomFuelBundle[] = "fuel_bundle";
constexpr char kPageGeomTransform[] = "transform";
constexpr char kPageGeomMirror[] = "mirror";
constexpr char kPageGeomSplit[] = "split";
constexpr char kPageGeomChamfer[] = "chamfer";
constexpr char kPageGeomFillet[] = "fillet";
constexpr char kPageGeomSketch2D[] = "sketch2d";

constexpr char kPagePreprocessMesh2d[] = "mesh2d";
constexpr char kPagePreprocessMesh3d[] = "mesh3d";

// --- Boundary pages ---
constexpr char kPageBoundarySolid[] = "page_boundary_solid";
constexpr char kPageBoundaryFace[] = "page_boundary_face";
constexpr char kPageBoundaryLine[] = "page_boundary_line";
constexpr char kPageBoundaryPoint[] = "page_boundary_point";

// =========================
// Solver / 分析类型
// =========================
constexpr char kActionSeepageKey[] = "seepage_analysis";
constexpr char kActionStressStrainKey[] = "stress_strain_analysis";
constexpr char kActionSlopeStabilityKey[] = "slope_stability_analysis";
constexpr char kActionCaveExcavationKey[] = "cave_excavation_analysis";
constexpr char kActionCaveBlockStabilityKey[] = "cave_block_stability_analysis";

// =======================================================
// Other：Key / Value / FileName（不属于 Event/Action/Page）
// =======================================================

// --- Project keys / files ---
constexpr char kProjectDirectoryKey[] = "project_dir";
constexpr char kPostProcessingProjectFileName[] = "postprocessing.json";
constexpr char kPreProcessingProjectFileName[] = "preprocessing.json";
constexpr char kMeshProjectFileName[] = "mesh.json";
constexpr char kMaterialProjectFileName[] = "material.json";
constexpr char kPhysicalFieldProjectFileName[] = "physical_field.json";
constexpr char kMeshSnapshotFileName[] = "mesh_snapshot.iiin.dat";
constexpr char kSolverProjectFileName[] = "solver.json";
constexpr char kSurrogateProjectFileName[] = "surrogate_model.json";

// --- Runtime values ---
constexpr char kValuePostScalar[] = "post_scalar";

// --- 网格类型：几维空间 ---
constexpr char kMeshDimension[] = "mesh_dimension";
constexpr char kMeshOpenFoamLayerRunning[] = "mesh_openfoam_layer_running"; // OpenFOAM addLayers 进程状态（仅运行期）

// --- CFD / OpenFOAM 边界层设置（由独立“边界层”页面维护） ---
constexpr char kMeshBoundaryLayerEnabled[] = "mesh_boundary_layer_enabled";
constexpr char kMeshBoundaryLayerDimension[] = "mesh_boundary_layer_dimension";
constexpr char kMeshBoundaryLayerFirstHeight[] = "mesh_boundary_layer_first_height";
constexpr char kMeshBoundaryLayerGrowthRate[] = "mesh_boundary_layer_growth_rate";
constexpr char kMeshBoundaryLayerLayers[] = "mesh_boundary_layer_layers";
constexpr char kMeshBoundaryLayerSampling[] = "mesh_boundary_layer_sampling";
constexpr char kMeshBoundaryLayerWallIds[] = "mesh_boundary_layer_wall_ids";


// Shared postprocessing UI and result organization.
constexpr char kActionPostProcessDisplayControl[] = "post_display_control";
constexpr char kActionPreprocessMeshDisplayPanel[] = "mesh_ctrl_display_panel"; // 仅打开显示控制面板，不切换当前结果/场景
constexpr char kAnalysisInputDirectoryName[] = u8"计算输入";
constexpr char kGeometryDataDirectoryName[] = u8"几何数据";
constexpr char kEventBrandingVisibilityChanged[] = "branding_visibility_changed";
constexpr char kEventSolverFinished[] = "solver_finished";
constexpr char kLegacyInputDirectoryName[] = "PREP";
constexpr char kPostResultDirectoryName[] = u8"计算结果";
constexpr char kProjectInputDirectoryName[] = u8"工程数据/计算输入";
constexpr char kSolverAnalysisManifestFileName[] = u8"分析信息.json";
} // namespace PublicConstants

#endif // PUBLICCONSTANT_H
