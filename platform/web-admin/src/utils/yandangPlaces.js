// OSM-derived geographic database, ODbL 1.0; see GIS_GEODATA_LICENSE.md.
// Retrieved 2026-10-03; community reference, not surveyed navigation data.
export default {
  type: 'FeatureCollection', coordinateSystem: 'WGS84', source: '© OpenStreetMap contributors · ODbL 1.0',
  features: [
    [7557777273, '百岗尖', 121.0502869, 28.3696886, 'peak'],
    [7557797148, '雁湖大尖', 121.0046827, 28.3579796, 'peak'],
    [8361465572, '大龙湫景区', 121.0492180, 28.3533652, 'landmark'],
    [8562417143, '东加岙村', 121.0523897, 28.3925896, 'settlement'],
    [8601262955, '龙西乡', 121.0425889, 28.3956287, 'settlement'],
    [11264560408, '凌云尖', 121.0368210, 28.3676969, 'peak'],
    [12556031543, '石佛洞', 121.0401696, 28.3766000, 'landmark'],
    [12556031546, '天下第一门', 121.0388419, 28.3768926, 'landmark'],
  ].map(([id, name, lng, lat, kind]) => ({ type: 'Feature', geometry: { type: 'Point', coordinates: [lng, lat] }, properties: { name, kind, sourceUrl: `https://www.openstreetmap.org/node/${id}` } })),
}
