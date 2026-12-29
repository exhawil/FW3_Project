#requires -Version 7.0
param([string]$Cli="$PSScriptRoot/../build/Release/fw3design-cli.exe")
$ErrorActionPreference='Stop'
function Assert-Design($ok,$why) {if(!$ok){throw $why}}
function Invoke-DesignEdit($doc,[string]$line,[int[]]$ids) {
    $json=$doc|& $Cli console - $line @ids
    Assert-Design ($LASTEXITCODE -eq 0 -and $json) $line
    $again=$json|& $Cli read -
    Assert-Design ($LASTEXITCODE -eq 0 -and $again) "cannot reload $line"
    return $again
}
function Assert-EditRejected($doc,[string]$line,[int[]]$ids) {
    $result=$doc|& $Cli console - $line @ids 2>$null
    Assert-Design ($LASTEXITCODE -ne 0 -and !$result) "accepted $line"
}
$one=& $Cli new|& $Cli add - quadrilateral 0 0 100
$pair=$one|& $Cli add - ellipse 20 20 60
$master=Invoke-DesignEdit $pair master 1,2
$copies=Invoke-DesignEdit $master 'instance 200 0 0.5 90' 1
$edited=Invoke-DesignEdit $copies 'f g' 3
$edited=Invoke-DesignEdit $edited 'f b' 1
$edited=Invoke-DesignEdit $edited 'i 4 r' 2
$a=($edited|ConvertFrom-Json).shapes
Assert-Design ($a.Count -eq 4 -and $a[2].instanceOf -eq 1 -and $a[3].instanceOf -eq 2) 'group references'
Assert-Design ($a[2].fillColor -eq '#00FF00' -and $a[3].strokeWidth -eq 4 -and $a[3].strokeColor -eq '#FF0000') 'override'
Assert-Design ($a[2].rotationDegrees -eq 90 -and $a[3].bounds.left -eq 235) 'independent transform'
$reset=Invoke-DesignEdit $edited reset 3
Assert-Design (($reset|ConvertFrom-Json).shapes[2].fillColor -eq '#0000FF') 'restore colors'
$update=$reset | & $Cli move - 2 10 0
Assert-Design (($update|ConvertFrom-Json).shapes[3].bounds.top -eq 40) 'master interior geometry'
$detached=Invoke-DesignEdit $update detach 3
$detached=Invoke-DesignEdit $detached 'f r' 1
Assert-Design (($detached|ConvertFrom-Json).shapes[2].fillColor -eq '#0000FF') 'detach'
$locked=$one|& $Cli lock - 1 on
Assert-EditRejected $locked 'instance' 1
$pin=Invoke-DesignEdit $pair 'pin after 10 0 50% -' 1,2
$pin=$pin|& $Cli bounds - 1 50 80 200 150
$b=($pin|ConvertFrom-Json).shapes[1].bounds
Assert-Design ($b.left -eq 260 -and $b.top -eq 125 -and $b.right -eq 360) 'pin gap and ratio'
Assert-EditRejected $pin 'pin center' 2,1
$pin=Invoke-DesignEdit $pin 'pin center' 2
Assert-Design (($pin|ConvertFrom-Json).shapes[1].bounds.left -eq 100) 'center'
$chain=$pin|& $Cli add - ellipse 0 0 30
$chain=Invoke-DesignEdit $chain 'pin bottom 0 -5 - 50%' 2,3
$chain=$chain|& $Cli move - 1 10 20
$b=($chain|ConvertFrom-Json).shapes[2].bounds
Assert-Design ($b.bottom -eq 200 -and $b.top -eq 170) 'chain'
$free=Invoke-DesignEdit $chain 'unpin' 3
Assert-Design (!($free|ConvertFrom-Json).shapes[2].pin) 'unpin'
$free=$pin|& $Cli delete - 1
Assert-Design (!($free|ConvertFrom-Json).shapes[0].pin) 'delete anchor'
$prop=Invoke-DesignEdit $one 'prop 10 20 80 30 90 0.5 40' 1
$a=($prop|ConvertFrom-Json).shapes[0]
Assert-Design ($a.vertices[2][0] -eq 10 -and $a.vertices[2][1] -eq 100 -and $a.rotationDegrees -eq 90 -and $a.strokeWidth -eq .5 -and $a.transparency -eq 40) 'properties'
Assert-EditRejected $master 'prop - - 50 70' 1
Assert-EditRejected $one 'prop - - - - - - 101' 1
$grid=Invoke-DesignEdit $one 'array 3 2 5 10' 1
$a=($grid|ConvertFrom-Json).shapes
Assert-Design ($a.Count -eq 6 -and $a[5].vertices[0][0] -eq 210 -and $a[5].vertices[0][1] -eq 110) 'grid'
$ring=Invoke-DesignEdit $one 'ring 12 100 turn' 1
$a=($ring|ConvertFrom-Json).shapes
Assert-Design ($a.Count -eq 13 -and $a[4].rotationDegrees -eq 90) 'ring'
$along=Invoke-DesignEdit $pair 'path 8 turn' 1,2
$a=($along|ConvertFrom-Json).shapes
Assert-Design ($a.Count -eq 10 -and [Math]::Abs(($a[2].vertices[0][0]+$a[2].vertices[2][0])/2-80) -lt .1) 'closed path'
$line=$one|& $Cli add - line 0 0 200
$along=Invoke-DesignEdit $line 'path 5' 1,2
Assert-Design (($along|ConvertFrom-Json).shapes.Count -eq 7) 'open path'
Assert-EditRejected $one 'array 5000 2 0 0' 1
$curve=Invoke-DesignEdit $one 'node 1 1 curve 20 -50 80 -50' 1
$nodes=$curve|& $Cli nodes - 1|ConvertFrom-Json
Assert-Design ($nodes.unit -eq 'DIP' -and $nodes.contours[0][0].out[1] -eq -50 -and $nodes.contours[0][1].in[0] -eq 80) 'inspect control points'
$curve=Invoke-DesignEdit $curve 'node 1 1 add' 1
$a=($curve|ConvertFrom-Json).shapes[0]
Assert-Design ($a.bezier[0].Count -eq 5 -and $a.bezier[0][1][0] -eq .5 -and $a.bezier[0][1][1] -eq 0) 'de Casteljau'
$curve=Invoke-DesignEdit $curve 'rr 90' 1
$a=($curve|ConvertFrom-Json).shapes[0]
Assert-Design ($a.bezier[0][1][0] -eq 1 -and $a.bezier[0][1][1] -eq .5) 'rotated curve'
$curve=Invoke-DesignEdit $curve 'node 1 1 straight' 1
$curve=Invoke-DesignEdit $curve 'node 1 2 del' 1
$curve=Invoke-DesignEdit $curve 'node 1 1 move 10 20' 1
Assert-Design (($curve|ConvertFrom-Json).shapes[0].bezier[0].Count -eq 4) 'move and delete'
Assert-EditRejected $curve 'node 1 8 del' 1
$overlap=$one|& $Cli add - quadrilateral 50 0 100
foreach($op in 'union','sub','intersect','xor'){
    $result=Invoke-DesignEdit $overlap "bool $op" 1,2
    $s=($result|ConvertFrom-Json).shapes
    $area=0
    foreach($part in $s[0].contours){
        $prev=$part[-1]
        foreach($pt in $part){$area+=$prev[0]*$pt[1]-$prev[1]*$pt[0];$prev=$pt}
    }
    $expected=@{union=15000;sub=5000;intersect=5000;xor=10000}
    Assert-Design ($s.Count -eq 1 -and [Math]::Abs($area/2) -eq $expected[$op]) "area $op"
}
$reverse=Invoke-DesignEdit $overlap 'bool sub' 2,1
Assert-Design (($reverse|ConvertFrom-Json).shapes[0].contours[0][0][0] -eq 100) 'sub order'
$hole=Invoke-DesignEdit $pair 'bool sub' 1,2
Assert-Design (($hole|ConvertFrom-Json).shapes[0].contours.Count -eq 2) 'cutout'
Assert-EditRejected $grid 'bool intersect' 1,6
$meta=Invoke-DesignEdit $pair 'meta panel container - -' 1
$meta=Invoke-DesignEdit $meta 'meta login button panel 로그인, 요청' 2
Assert-EditRejected $meta 'meta panel button - -' 2
Assert-EditRejected $meta 'meta panel container login -' 1
$prompt=($meta|& $Cli handoff -) -join "`n"
Assert-Design ($prompt.Contains('"id": "login"') -and $prompt.Contains('"parent": 1') -and $prompt.Contains('"action": "로그인, 요청"')) 'LLM'
$layer=$meta|& $Cli layers - button |ConvertFrom-Json
Assert-Design ($layer.name -eq 'login' -and $layer.role -eq 'button') 'semantic search'
$stack=$meta|& $Cli stack - front 1|& $Cli read -|ConvertFrom-Json
Assert-Design ($stack.shapes[0].parent -eq 2 -and $stack.shapes[1].id -eq 'panel') 'stable parent after reorder'
$text=& $Cli new|& $Cli vector-text - 'PORT 08' 120 50 200 60
$multi=Invoke-DesignEdit $text 'array 12 15 50 20' 1
Assert-Design (($multi|ConvertFrom-Json).shapes[179].contoursOf -eq 1) 'shared contours'
$ratio=$multi|& $Cli coordinates - normalized|& $Cli read -|ConvertFrom-Json
Assert-Design ($ratio.shapes.Count -eq 180 -and $ratio.shapes[1].contoursOf -eq 1) 'normalized path references'
$broken=($multi -join "`n").Replace('"contoursOf": 1','"contoursOf": 5000')|& $Cli read - 2>$null
Assert-Design ($LASTEXITCODE -ne 0 -and !$broken) 'dangling path'
$temp=Join-Path ([IO.Path]::GetTempPath()) ([guid]::NewGuid().ToString())
try {
    $curve|& $Cli write - "$temp.fw3design" >$null
    & $Cli preview "$temp.fw3design" "$temp.png" --fit-objects
    Assert-Design ($LASTEXITCODE -eq 0 -and (Get-Item "$temp.png").Length -gt 100) 'PNG'
    & $Cli pdf "$temp.fw3design" "$temp.pdf" --fit-objects
    $pdf=[Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes("$temp.pdf"))
    Assert-Design ($LASTEXITCODE -eq 0 -and $pdf.Contains('f*') -and !$pdf.Contains('/Image')) 'vector PDF'
}finally{
    Remove-Item -LiteralPath "$temp.fw3design","$temp.png","$temp.pdf" -ErrorAction SilentlyContinue
}
'All seven design tool checks passed.'
