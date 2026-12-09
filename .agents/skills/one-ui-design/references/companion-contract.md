# 표면별 구현 계약

| 대상 | 기준 소스 | 그대로 가져올 것 |
|---|---|---|
| 접힌 바와 펼친 홈 | `native/src/dock/CompanionAppearance.h`: `RibbonGlass`, `StripInk`; `native/src/dock/TopBarReference.cpp`: `PaintReferenceGlass` | 중심 캡슐과 홈은 Quick과 같은 `Surface` 호스트 배경을 하나만 쓴다. 이동하는 둥근 외곽에 맞춰 블러를 자르고 기존 `GlassEdge`와 `Film`으로 마감한다. 별도의 독 테마를 존중하고, 블러를 끄거나 합성기가 지원하지 않으면 읽을 수 있는 불투명 표면을 쓴다. 바깥쪽 위젯 레일의 `Strip`과 하단 독은 이 배경을 중복 생성하지 않는다. |
| 홈 레이아웃 | `native/src/dock/CompanionHomeContent.h`: Layout, Area, Hit, Readout, Reveal, Paint | 좁은 폭과 넓은 폭에서 pod 줄바꿈을 보존한다. 기존 305 DIP 분기 전후에서 긴 한국어와 퍼센트 값을 검사한다. 그린 사각형과 클릭 가능한 사각형을 따로 계산하지 않는다. |
| 빠른 설정 | `native/src/launcher/QuickPanel.cpp`: Content, DrawTile, DrawSlider | 기본 시트 380×713 DIP, 외곽 반경 30, 좌우 여백 18, 격자 간격 10은 Quick 기준이지 홈의 강제 치수가 아니다. 시간 28·날짜 12의 대비, 42 DIP 상태 원과 wide 타일 22 DIP glyph, 13/10.5 제목·부제 조합을 해당 문맥에서 재사용한다. |
| 상태·볼륨 | QuickPanel, `native/src/ui/PillSlider.h` | 실제 활성은 material::OnFace/OnInk, 비활성은 기존 비활성 face, 아이콘은 glyphs::Draw. 볼륨과 지원되는 화면의 밝기는 빠른 설정과 같은 DrawGlassSlider를 사용하고 실제 Brightness 백엔드에 연결한다. quick_look의 모서리와 원형 컨트롤은 별도 복제하지 않는다. |
| 알림 | `native/src/launcher/NoticePanel.cpp` 및 NoticeSwipe | 발신 아이콘, 그룹 건수, 펼침, 지우기/설정은 기존 알림 시트에 둔다. 그룹을 펼칠 때 시트 전체를 닫았다 열지 않는다. 알림이 없으면 실제 빈 상태를 표시한다. |
| 내부 설정 | `native/src/settings/SettingsPaint.cpp`: PaletteFor | 기존 설정의 그룹/행/하위 페이지/뒤로 이동 패턴을 따른다. 설정 배경·카드·구분선은 명색 #F3F3F6/#FFFFFF/#E2E2E6, 암색 #101114/#1C1D22/#36373D; 강조 #3478FD. 이 색상표를 DockPlate 대신 덮어쓰지 않는다. |

## 입력 및 모션

- 아이콘 전용 컨트롤은 한국어 접근성 이름, 실제 토글 상태와 키보드 포커스를 제공한다. Home의 앱 설정, 연결 설정, 실제 빠른 설정, 알림을 같은 동작으로 매핑하지 않는다. 기존 native-quick 선택을 무시하지 않는다.
- 위젯 추가와 이동은 좌·중·우 슬롯에서 같은 규칙으로 작동해야 한다. 드래그 시작과 일반 클릭을 구별하고 Escape 취소 및 포커스 복귀를 검증한다. 하단바 위젯 끄기는 상단바 배치와 독립이어야 한다.
- `native/src/ui/CompanionMotion.h`의 Spring::Target/Step 및 현재 panel pose에서 전환한다. 바의 기준점은 고정하고 외곽이 먼저 바뀐 뒤 글자·아이콘이 따라온다. 반대 입력은 진행 중인 위치에서 역전한다. 빠른 설정 상세는 기존 외곽 안에서 내용만 교체한다.
- 닫혀 있거나 정지하면 프레임 타이머를 멈춘다. 모션 감소에서는 바운스 없이 같은 최종 상태와 포커스를 제공한다. 광학 왜곡, 항상 도는 셰이더, 원격 서비스 샘플 숫자를 추가하지 않는다. 표시할 로컬 기능이 없으면 없는 상태를 정직하게 표시한다.
